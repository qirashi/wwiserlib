#include "encode.h"
#include "layout.h"
#include "pieces.h"
#include "tree_access.h"

#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <format>
#include <fstream>
#include <optional>
#include <span>
#include <tuple>
#include <unordered_map>

namespace wwiser {
namespace {

using detail::Piece;

// Something to write at an offset of the original data.
struct Step {
    enum class Kind : std::uint8_t { Insert, Node, Remove };

    std::size_t offset = 0;
    std::size_t size = 0;  // original bytes taken
    Kind kind = Kind::Node;
    const Node* node = nullptr;            // Kind::Node
    const Insertion* insertion = nullptr;  // Kind::Insert
    std::size_t depth = 0;                 // of the insertion's container
    std::size_t sequence = 0;
};

// Insertions at the same offset go first, the deepest container first (it
// ends there, its parents may not), then in the order they were added.
bool step_before(const Step& a, const Step& b) {
    const auto rank = [](const Step& step) { return step.kind == Step::Kind::Insert ? 0 : 1; };
    return std::tuple(a.offset, rank(a), b.depth, a.sequence) < std::tuple(b.offset, rank(b), a.depth, b.sequence);
}

// Where a range of the original data went in the output.
struct Segment {
    std::size_t source_start;
    std::size_t source_end;
    std::size_t out_start;
    std::size_t out_end;
    const Insertion* insertion = nullptr;
};

void collect_size_fields(const Node& node, std::vector<const Field*>& sizes) {
    if (node.kind() == NodeKind::Field) {
        if (static_cast<const Field&>(node).is_size()) {
            sizes.push_back(static_cast<const Field*>(&node));
        }
        return;
    }
    for (const auto& child : node.children()) {
        collect_size_fields(*child, sizes);
    }
}

// Writes `scope` (the whole bank, or one node of it) in the order of the
// original data, with the removals and insertions inside it, then patches
// the size fields.
class BankWriter {
public:
    BankWriter(const Root& bank, const Node& scope, const Field* omit_gap = nullptr, const Field* skip_patch = nullptr,
               std::optional<std::span<const std::uint8_t>> xorpad = std::nullopt)
        : bank_(bank),
          scope_(scope),
          source_(bank.reader()),
          big_endian_(bank.big_endian()),
          omit_gap_(omit_gap),
          skip_patch_(skip_patch) {
        if (&scope == &bank) {
            xorpad_ = xorpad.value_or(source_.xorpad());
            rekey_ = !std::ranges::equal(xorpad_, source_.xorpad());
            end_ = source_.size();
            return;
        }
        const auto extent = detail::contiguous_extent(bank, scope);
        if (!extent) {
            throw Error(std::format("{} has no bytes to write", scope.name()));
        }
        if (extent->start < bank.reader().xorpad().size()) {
            throw Error(std::format("{} is in the encrypted part of the bank", scope.name()));
        }
        cursor_ = extent->start;
        end_ = extent->end;
    }

    std::vector<std::uint8_t> write() {
        out_.reserve(end_ - cursor_ - (omit_gap_ ? omit_gap_->size() : 0));
        for_each_step([this](const Step& step) {
            copy_source_to(step.offset);
            const auto start = logical_size();
            write_step(step);
            add_segment({step.offset, cursor_, start, logical_size(), step.insertion});
            return true;
        });
        copy_source_to(end_);

        std::vector<const Field*> sizes;
        collect_size_fields(scope_, sizes);
        for (const Field* size : sizes) {
            if (size != skip_patch_) {
                patch_size(*size);
            }
        }
        return std::move(out_);
    }

    std::optional<std::size_t> omitted_offset() const noexcept { return omitted_offset_; }

    // Output size of everything before the first step `stop` accepts.
    template <class Stop>
    std::size_t size_before(Stop stop) {
        std::optional<std::size_t> size;
        for_each_step([&](const Step& step) {
            copy_source_to(step.offset);
            if (stop(step)) {
                size = out_.size();
                return false;
            }
            write_step(step);
            return true;
        });
        if (!size) {
            throw Error("written_offset: the node isn't written");
        }
        return *size;
    }

    const WriteStats& stats() const noexcept { return stats_; }

private:
    bool whole_bank() const noexcept { return &scope_ == &bank_; }

    // Calls `visit` with each step until it returns false: the pieces in
    // offset order (the tree order where they tie), with the removals and
    // insertions merged in; a node goes before a removal it ties with.
    template <class Visit>
    void for_each_step(Visit visit) const {
        std::vector<Piece> pieces;
        detail::collect_pieces(scope_, pieces);
        if (!std::ranges::is_sorted(pieces, {}, &Piece::offset)) {  // prop bundles: all ids, then all values
            std::ranges::stable_sort(pieces, {}, &Piece::offset);
        }
        const auto edits = edit_steps();
        auto edit = edits.begin();
        for (const Piece& piece : pieces) {
            const Step step{piece.offset, piece.size, Step::Kind::Node, piece.node};
            for (; edit != edits.end() && step_before(*edit, step); ++edit) {
                if (!visit(*edit)) {
                    return;
                }
            }
            if (!visit(step)) {
                return;
            }
        }
        for (; edit != edits.end(); ++edit) {
            if (!visit(*edit)) {
                return;
            }
        }
    }

    // The removals and insertions within the scope, in their order.
    std::vector<Step> edit_steps() const {
        std::vector<Step> steps;
        for (const Removal& removal : bank_.removals()) {
            if (removal.offset >= cursor_ && removal.offset + removal.size <= end_) {
                steps.push_back({removal.offset, removal.size, Step::Kind::Remove});
            }
        }
        const auto& insertions = bank_.insertions();
        for (std::size_t i = 0; i < insertions.size(); ++i) {
            const Insertion& insertion = insertions[i];
            if (detail::is_within(insertion.container, scope_)) {
                steps.push_back({insertion.offset, 0, Step::Kind::Insert, nullptr, &insertion,
                                 detail::depth(*insertion.container), i});
            }
        }
        std::ranges::stable_sort(steps, step_before);
        return steps;
    }

    void write_step(const Step& step) {
        switch (step.kind) {
            case Step::Kind::Insert: write_insertion(*step.insertion); break;
            case Step::Kind::Remove: break;
            case Step::Kind::Node: write_node(*step.node, step.offset, step.size); break;
        }
        cursor_ = step.offset + step.size;
    }

    void write_node(const Node& node, std::size_t offset, std::size_t size) {
        if (node.kind() != NodeKind::Field) {
            append_source(offset, size);
            return;
        }
        const auto& field = static_cast<const Field&>(node);
        if (field.is_size()) {
            size_positions_[&field] = {out_.size(), logical_size()};
        }
        write_field(field);
    }

    void write_field(const Field& field) {
        const auto start = logical_size();
        if (field.type() == FieldType::Gap) {
            if (field.edited_bytes()) {
                const auto bytes = field.bytes();
                out_.insert(out_.end(), bytes.begin(), bytes.end());
            } else if (&field == omit_gap_) {
                omitted_offset_ = out_.size();
                omitted_ += field.size();
            } else {
                append_source(field.offset(), field.size());  // also bytes kept on disk
            }
            return;
        }
        const auto physical_start = out_.size();
        detail::append_value(out_, field.type(), field.value(), big_endian_);
        apply_xorpad(field.type(), physical_start, start);
        if (field.type() == FieldType::Str && field.size() > logical_size() - start) {
            out_.resize(physical_start + field.size(), 0);  // the null the reader dropped
        }
    }

    // The xorpad over the bytes written from `start`, like the reader applies it.
    void apply_xorpad(FieldType type, std::size_t physical_start, std::size_t logical_start) {
        if (logical_start >= xorpad_.size() || !detail::uses_xorpad(type)) {
            return;
        }
        for (std::size_t i = 0; i < out_.size() - physical_start && logical_start + i < xorpad_.size(); ++i) {
            out_[physical_start + i] ^= xorpad_[logical_start + i];
        }
    }

    // A written range of the original data; one that follows the last and
    // kept its size, as the last did, makes it longer.
    void add_segment(const Segment& segment) {
        if (!segments_.empty() && !segment.insertion) {
            Segment& last = segments_.back();
            const bool follows =
                !last.insertion && last.source_end == segment.source_start && last.out_end == segment.out_start;
            const auto kept = [](const Segment& s) { return s.source_end - s.source_start == s.out_end - s.out_start; };
            if (follows && kept(last) && kept(segment)) {
                last.source_end = segment.source_end;
                last.out_end = segment.out_end;
                return;
            }
        }
        segments_.push_back(segment);
    }

    void write_insertion(const Insertion& insertion) {
        if (logical_size() < xorpad_.size()) {
            throw Error(std::format("can't insert {} into the encrypted part of the bank", insertion.label));
        }
        out_.insert(out_.end(), insertion.bytes.begin(), insertion.bytes.end());
    }

    // Bytes of a value written at `position`, with the xorpad applied like the reader does.
    std::vector<std::uint8_t> encoded(FieldType type, const FieldValue& value, std::size_t position) const {
        auto bytes = detail::encode_value(type, value, big_endian_);
        if (detail::uses_xorpad(type)) {
            for (std::size_t i = 0; i < bytes.size() && position + i < xorpad_.size(); ++i) {
                bytes[i] ^= xorpad_[position + i];
            }
        }
        return bytes;
    }

    // A size counts the bytes after its field up to the end of its object.
    void patch_size(const Field& field) {
        const Node* parent = field.parent();
        const auto* owner = parent->kind() == NodeKind::Object ? static_cast<const Object*>(parent) : nullptr;
        if (!owner || !owner->bound_end()) {
            throw Error(std::format("size field {} has no bounded object", field.name()));
        }
        const auto position = size_positions_.at(&field);
        const auto end = object_end(*owner);
        const auto size = static_cast<std::int64_t>(end - position.logical - field.size());
        const auto bytes = encoded(field.type(), detail::normalize_value(field.type(), size), position.logical);
        if (bytes.size() != field.size()) {
            throw Error(std::format("size field {} can't be patched", field.name()));
        }
        std::ranges::copy(bytes, out_.begin() + static_cast<std::ptrdiff_t>(position.physical));
    }

    // Output end of an object: where its bound went, plus what was inserted
    // into it right there.
    std::size_t object_end(const Object& object) const {
        const auto bound = *object.bound_end();
        auto end = out_position(bound);
        auto it = std::ranges::lower_bound(segments_, bound, {}, &Segment::source_start);
        for (; it != segments_.end() && it->source_start == bound && it->insertion; ++it) {
            if (detail::is_within(it->insertion->container, object)) {
                end = it->out_end;
            }
        }
        return end;
    }

    // Output position of an offset of the original data, before anything
    // inserted there: a boundary of a written step, or inside a step that kept its size.
    std::size_t out_position(std::size_t source_offset) const {
        const auto it = std::ranges::lower_bound(segments_, source_offset, {}, &Segment::source_start);
        if (it != segments_.end() && it->source_start == source_offset) {
            return it->out_start;
        }
        if (it == segments_.begin()) {
            throw Error(std::format("offset 0x{:x} is outside the written data", source_offset));
        }
        const Segment& segment = *std::prev(it);
        if (source_offset >= segment.source_end) {
            return segment.out_end;
        }
        if (segment.source_end - segment.source_start != segment.out_end - segment.out_start) {
            throw Error(std::format("offset 0x{:x} is inside data that changed its size", source_offset));
        }
        return segment.out_start + (source_offset - segment.source_start);
    }

    void copy_source_to(std::size_t end) {
        if (end < cursor_) {
            throw Error(std::format("node at 0x{:x} overlaps data written up to 0x{:x}", end, cursor_));
        }
        if (end > end_) {
            throw Error(std::format("node at 0x{:x} is past the end of the written data", end));
        }
        if (end == cursor_) {
            return;
        }
        if (!whole_bank()) {
            throw Error(std::format("{} is not stored in one piece", scope_.name()));
        }
        stats_.uncovered_bytes += end - cursor_;
        const auto start = logical_size();
        append_source(cursor_, end - cursor_);
        add_segment({cursor_, end, start, logical_size()});
        cursor_ = end;
    }

    std::size_t logical_size() const noexcept { return out_.size() + omitted_; }

    void append_source(std::size_t offset, std::size_t size) {
        const auto physical = out_.size();
        const auto logical = logical_size();
        source_.append_to(out_, offset, size);
        if (rekey_) {
            rekey(physical, logical, offset);
        }
    }

    // Bytes copied as they were keep the key they were stored with: the
    // header's new key goes over them in its place.
    void rekey(std::size_t physical, std::size_t logical, std::size_t offset) {
        const auto old_key = source_.xorpad();
        const auto key_at = [](std::span<const std::uint8_t> key, std::size_t at) {
            return at < key.size() ? key[at] : std::uint8_t{0};
        };
        for (std::size_t i = 0; physical + i < out_.size(); ++i) {
            if (offset + i >= old_key.size() && logical + i >= xorpad_.size()) {
                break;
            }
            out_[physical + i] ^= key_at(old_key, offset + i) ^ key_at(xorpad_, logical + i);
        }
    }

    struct SizePos {
        std::size_t physical = 0;
        std::size_t logical = 0;
    };

    const Root& bank_;
    const Node& scope_;
    const Reader& source_;
    std::span<const std::uint8_t> xorpad_;  // the key the bytes are written with
    bool rekey_ = false;                    // another key than the one they were read with
    bool big_endian_;
    const Field* omit_gap_ = nullptr;
    const Field* skip_patch_ = nullptr;
    std::size_t omitted_ = 0;
    std::optional<std::size_t> omitted_offset_;
    std::size_t cursor_ = 0;  // original bytes up to here are written
    std::size_t end_ = 0;
    std::vector<std::uint8_t> out_;
    std::vector<Segment> segments_;
    std::unordered_map<const Field*, SizePos> size_positions_;
    WriteStats stats_;
};

}  // namespace

std::vector<std::uint8_t> write_bank(const Root& bank, WriteStats* stats) {
    return write_bank(bank, WriteOptions{}, stats);
}

std::vector<std::uint8_t> write_bank(const Root& bank, const WriteOptions& options, WriteStats* stats) {
    BankWriter writer(bank, bank, nullptr, nullptr, options.xorpad);
    auto bytes = writer.write();
    if (stats) {
        *stats = writer.stats();
    }
    return bytes;
}

void write_bank_file(const Root& bank, const std::filesystem::path& file) {
    const auto bytes = write_bank(bank);
    std::ofstream stream(file, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        throw Error(std::format("can't write {}", path_to_utf8(file)));
    }
}

std::vector<std::uint8_t> node_bytes(const Node& node) {
    return BankWriter(node.root(), node).write();
}

namespace detail {

std::size_t written_offset(const Root& bank, const Node* node, const Insertion* insertion) {
    return BankWriter(bank, bank).size_before([&](const Step& step) {
        return insertion ? step.insertion == insertion : step.kind == Step::Kind::Node && is_within(step.node, *node);
    });
}

std::vector<std::uint8_t> node_bytes_for_check(const Node& node, const Field* unpatched_size) {
    return BankWriter(node.root(), node, nullptr, unpatched_size).write();
}

std::unique_ptr<Reader> write_bank_reader(const Root& bank, const Field* unpatched_size) {
    const auto disk = bank.reader().disk();
    const Field* payload = detail::media_chunks(bank).payload;
    if (disk && payload && !payload->edited_bytes() && payload->offset() == disk->offset &&
        payload->size() == disk->size) {
        BankWriter writer(bank, bank, payload, unpatched_size);
        auto bytes = writer.write();
        if (const auto offset = writer.omitted_offset()) {
            auto moved = *disk;
            moved.offset = *offset;
            return std::make_unique<Reader>(std::move(bytes), std::move(moved));
        }
        return std::make_unique<Reader>(std::move(bytes));
    }
    return std::make_unique<Reader>(BankWriter(bank, bank, nullptr, unpatched_size).write());
}

}  // namespace detail

std::vector<std::uint8_t> encode_field(const Root& bank, FieldType type, const FieldValue& value) {
    return detail::encode_value(type, detail::normalize_value(type, value), bank.big_endian());
}

}  // namespace wwiser
