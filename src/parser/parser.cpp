#include <wwiser/errors.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>

#include <algorithm>
#include <format>
#include <map>
#include <utility>

namespace wwiser {

std::string path_to_utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path utf8_to_path(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

Parser::Parser(Logger logger, ParseOptions options) : logger_(std::move(logger)), options_(std::move(options)) {}

void Parser::log(LogLevel level, std::string_view message) const {
    if (logger_) {
        logger_(level, message);
    }
}

std::vector<std::string> Parser::parse_banks(std::span<const std::filesystem::path> files) {
    std::vector<std::string> loaded;
    for (const auto& file : files) {
        if (parse_bank(file)) {
            loaded.push_back(path_to_utf8(file));
        }
    }
    log(LogLevel::Info, "parser: done");
    return loaded;
}

bool Parser::parse_bank(const std::filesystem::path& file) {
    const std::string filename = path_to_utf8(file);
    const auto already_loaded =
        std::ranges::any_of(banks_, [&](const LoadedBank& bank) { return bank.filename == filename; });
    if (already_loaded) {
        log(LogLevel::Info, std::format("parser: ignoring {} (already parsed)", filename));
        return false;
    }

    log(LogLevel::Info, std::format("parser: parsing {}", filename));
    try {
        auto root = parse_bank_file(file, options_, logger_);
        if (root->error_count() > 0) {
            log(LogLevel::Info, std::format("parser: ERRORS! {} found (report issue)", root->error_count()));
        }
        if (root->skip_count() > 0) {
            log(LogLevel::Info, std::format("parser: SKIPS! {} found (report issue)", root->skip_count()));
        }
        const auto size = root->reader().size();
        root->set_names(names_);
        banks_.push_back({filename, std::move(root), size});
        return true;
    } catch (const VersionError& e) {
        log(LogLevel::Info, std::format("parser: {}", e.what()));
    } catch (const ReaderError& e) {
        log(LogLevel::Error, std::format("parser: error parsing {} (corrupted file?), error:\n{}", filename, e.what()));
    } catch (const std::exception& e) {
        log(LogLevel::Error, std::format("parser: error parsing {}: {}", filename, e.what()));
    }
    return false;
}

bool Parser::unload_bank(std::string_view filename) {
    const auto it = std::ranges::find(banks_, filename, &LoadedBank::filename);
    if (it == banks_.end()) {
        log(LogLevel::Warning, std::format("parser: can't unload {}", filename));
        return false;
    }
    log(LogLevel::Info, std::format("parser: unloading {}", filename));
    banks_.erase(it);
    return true;
}

void Parser::set_names(std::shared_ptr<Names> names) {
    names_ = std::move(names);
    for (auto& bank : banks_) {
        bank.root->set_names(names_);
    }
}

std::vector<std::string> Parser::filenames() const {
    std::vector<std::string> names;
    for (const auto& bank : banks_) {
        names.push_back(bank.filename);
    }
    return names;
}

std::vector<const Root*> Parser::banks(MultibankMode mode) const {
    // Banks with the same id and language are "clones" (e.g. updates); the mode
    // decides which ones are kept and in what order.
    using Key = std::pair<std::optional<std::int64_t>, std::int64_t>;
    struct Kept {
        const Root* root;
        std::size_t size;
    };
    std::map<Key, Kept> kept;
    std::vector<const Root*> result;

    for (const auto& bank : banks_) {
        const Root* root = bank.root.get();
        const Key key{root->id(), root->lang()};

        const auto found = kept.find(key);
        if (found == kept.end()) {
            kept.emplace(key, Kept{root, bank.size});
            result.push_back(root);
            continue;
        }

        Kept& old = found->second;
        const auto position = std::ranges::find(result, old.root);
        const auto replace = [&] {
            *position = root;
            old = {root, bank.size};
        };

        switch (mode) {
            case MultibankMode::Manual: result.push_back(root); break;
            case MultibankMode::Auto:
                if (bank.size > old.size) {
                    result.insert(position, root);
                } else {
                    result.push_back(root);
                }
                break;
            case MultibankMode::First: break;
            case MultibankMode::Last: replace(); break;
            case MultibankMode::Biggest:
                if (bank.size > old.size)
                    replace();
                break;
            case MultibankMode::BiggestLast:
                if (bank.size >= old.size)
                    replace();
                break;
            case MultibankMode::Smallest:
                if (bank.size < old.size)
                    replace();
                break;
        }
    }
    return result;
}

}  // namespace wwiser
