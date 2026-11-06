#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Wwise ShortIDs of named objects: 32-bit FNV-1 of the lowercase name.

namespace wwiser::fnv {

// Hash of a name, case-insensitive (ASCII).
std::uint32_t hash(std::string_view name) noexcept;

// Hash of an already lowercase name.
std::uint32_t hash_lower(std::string_view lowname) noexcept;

// Names Wwise hashes as is: [a-z_][a-z0-9_]*.
bool is_hashable(std::string_view lowname) noexcept;

// Looser names some objects (buses, languages) also hash: [a-z_0-9][a-z0-9_()\- ,]*.
bool is_hashable_extended(std::string_view lowname) noexcept;

// Name that hashes to `id` by changing the last char of a close name ("bgm0" -> "bgm9").
// IDs that differ only in the last byte come from names that differ only in the last char.
std::optional<std::string> unfuzzy(std::uint32_t id, std::string_view hashname);

// Names for IDs whose name is unknown. Events, busses and game syncs get
// the FNV-1 hash of their name as ID, so a made-up name would change the ID
// and the game would no longer find the object. FNV-1 can be undone step by
// step, so a meet-in-the-middle search finds a short name with the same
// hash: "id_<7 chars>_<id>".
class HashNameFinder {
public:
    // A name whose hash (of the lowercase name) is `id`. Built lazily: the
    // first call fills a table of 1.9 million hashes.
    std::optional<std::string> find(std::uint32_t id);

private:
    void build_table();

    struct Entry {
        std::uint32_t hash;
        std::uint32_t index;  // of the 4-char middle part
    };
    std::vector<Entry> table_;  // sorted by hash
};

}  // namespace wwiser::fnv
