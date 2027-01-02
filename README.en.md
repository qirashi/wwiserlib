# wwiserlib

[Русский](README.md) | **English**

A C++20 library for Wwise SoundBanks (`.bnk`) and file packages (`.pck`). No dependencies beyond the standard library.

- Parses a bank into a tree of every field: name, type, offset, size, value.
- Dumps banks to XML in the `wwiser -d xml` format.
- Resolves names from companion files: `SoundbanksInfo.xml/.json`, `<bank>.xml/.json/.txt`,
  `PluginInfo.xml/.json`, `Wwise_IDs.h`, `wwnames.txt`, `wwnames.db3`.
- Links objects: event → actions → containers → sounds → `.wem`.
- Writes the tree back to a byte-identical `.bnk`, recomputing sizes.
- Edits banks: field values, properties, adding, copying and removing HIRC objects, list items
  and `.wem` files, music lengths for a new `.wem`.
- Reads, extracts and writes `.pck`: replacing, adding and removing banks and `.wem` files. Large
  packages are read from disk on demand.
- Finds banks and events through SoundbanksInfo without parsing the banks.

Bank versions from v26 (Wwise 2007) to v176 (Wwise 2026.1). Checked on real games: v46 (Limbo),
v135 (World of Tanks Blitz), v140 (Atomic Heart, The Callisto Protocol) and v150 (World of
Tanks); generated banks for v145, v154, v172 and v176 are verified too, other versions are
ported from wwiser's code.

[Quick start](#quick-start) · [Examples](#library-examples) · [Tools](#tools) · [Build](#building) · [Tests](#tests)

## Quick start

Download the [release](https://github.com/qirashi/wwiserlib/releases) for your OS and compiler. Extract it and point `CMAKE_PREFIX_PATH` at the directory containing `include/` and `lib/`. The example requires CMake 3.25+ and C++20 with `std::format`.

Create `CMakeLists.txt` and `main.cpp` in the same folder. The CMake package name is `wwiser`.

```cmake
cmake_minimum_required(VERSION 3.25)
project(bank_info LANGUAGES CXX)

find_package(wwiser 2 CONFIG REQUIRED)
add_executable(bank_info main.cpp)
target_link_libraries(bank_info PRIVATE wwiser::wwiser)
```

If the library sources are in `external/wwiserlib`, replace `find_package(...)` with `add_subdirectory(external/wwiserlib)` and omit `CMAKE_PREFIX_PATH`.

The program prints the bank version and chunk names. Pass an optional second path to write an XML dump.

```cpp
#include <wwiser/wwiser.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        std::cerr << "Usage: bank_info bank.bnk [dump.xml]\n";
        return 2;
    }
    try {
        auto bank = wwiser::parse_bank_file(argv[1]);
        std::cout << "Bank version: " << bank->version() << '\n';
        for (const auto* chunk : bank->children()) {
            std::cout << chunk->name() << '\n';
        }
        if (argc == 3) {
            const wwiser::Root* banks[] = {bank.get()};
            wwiser::write_xml_file(banks, argv[2]);
        }
        if (bank->error_count() != 0) {
            std::cerr << "Parse errors: " << bank->error_count() << '\n';
            return 1;
        }
    } catch (const wwiser::Error& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
```

For GCC with Ninja, replace `path/to/wwiserlib` with the absolute path to the extracted package. On Windows run `build/bank_info.exe`.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DCMAKE_PREFIX_PATH="path/to/wwiserlib"
cmake --build build
./build/bank_info Init.bnk Init.xml
```

For MSVC and Visual Studio 2026, use a separate build directory.

```bat
cmake -S . -B build-vs -G "Visual Studio 18 2026" -A x64 -DCMAKE_PREFIX_PATH="C:/sdk/wwiserlib"
cmake --build build-vs --config Release
build-vs\Release\bank_info.exe Init.bnk Init.xml
```

## Library examples

Paste the following functions above `main()` in the example. Write to a separate output file. Use object, media and language IDs from your own banks and reports.

[Events](#find-a-bank-by-event) · [Links](#multiple-banks-names-and-links) · [Metadata](#wwise-metadata) · [Extract WEM](#extract-and-inspect-wem-data) · [Replace WEM](#replace-an-embedded-wem-and-save) · [Music](#music-duration) · [HIRC](#hirc-fields-and-objects) · [PCK](#pck-packages)

### Find a bank by event

`read_info_banks()` reads `SoundbanksInfo.json`, `SoundbanksInfo.xml` and per-bank reports. You can search without opening any `.bnk` files.

```cpp
void find_event(const fs::path& report, std::string_view name) {
    for (const auto& bank : wwiser::read_info_banks(report)) {
        for (const auto& event : bank.events) {
            if (event.name == name) {
                std::cout << bank.path << ' ' << bank.language << ' ' << event.id << '\n';
            }
        }
    }
}
```

### Multiple banks, names and links

Load event and sound banks together. `Hierarchy` follows events through actions and containers to their sources. The media ID `source_id` can differ from the `CAkSound` object ID.

```cpp
void list_events(const std::vector<fs::path>& files, const fs::path& database = {}) {
    wwiser::Parser parser([](wwiser::LogLevel, std::string_view message) {
        std::cerr << message << '\n';
    });
    parser.parse_banks(files);
    const auto banks = parser.banks();
    if (banks.empty()) {
        throw wwiser::Error("No readable banks");
    }
    auto names = std::make_shared<wwiser::Names>();
    names->set_unescape_json(true);
    names->load_for_banks(banks, {}, {.json_over_xml = true});
    if (!database.empty() && !names->load_database(database)) {
        throw wwiser::Error("Cannot load name database");
    }
    parser.set_names(names);

    const wwiser::Hierarchy hierarchy(banks);
    for (const auto* event : hierarchy.events()) {
        const auto id = wwiser::Hierarchy::id(*event);
        if (!id) {
            continue;
        }
        std::cout << *id << ' ' << names->object_path(*id) << '\n';
        for (const auto& ref : hierarchy.media(*event)) {
            std::cout << "  " << ref.source_id << ' ' << names->source_wav(ref.source_id, "SFX");
            if (const auto media = hierarchy.find_media(ref.source_id)) {
                std::cout << " in " << media->bank->filename();
            }
            std::cout << '\n';
        }
    }
}
```

Call `list_events({"Events.bnk", "Sounds.bnk"}, "wwnames.db3");`. The name database is optional. With `json_over_xml = true`, JSON supplies the names and XML fills in missing object paths. For voices, replace `SFX` with the language name in the report.

### Wwise metadata

`Names::load_for_banks()` discovers companion reports automatically. To load one file, use `load_soundbanks_json()`, `load_soundbanks_xml()` or `load_plugin_info()`.

```cpp
void show_metadata(const wwiser::Names& names, std::uint32_t plugin_id, std::int64_t group_id) {
    for (const auto& report : names.loaded_reports()) {
        std::cout << report.file << '\n';
    }
    if (const auto* plugin = names.plugin(plugin_id)) {
        std::cout << plugin->name << ' ' << plugin->dll << '\n';
    }
    for (const auto id : names.group_values(group_id, true)) {
        std::cout << id << ' ' << names.object_path(id) << '\n';
    }
}
```

Pass `true` to `group_values()` for States and `false` for Switches. `rows()` exposes all name entries. `has_source_wav(id)` includes conflicting paths, so `source_wav()` may still be empty. `add_source_wav(id, "fx/hit.wav", "SFX")` adds a path without creating a `NameRow`.

### Extract and inspect WEM data

Check `MediaRef::storage` on the source to decide where to look for audio and which bytes to replace.

| `MediaStorage` | Audio location |
|---|---|
| `Bank` | The entire WEM is in the bank's `DATA` chunk. |
| `Prefetch` | Only the beginning is in the bank. Update the streamed file too. |
| `Streamed` | A separate file or an entry in a `.pck`. |

`bank_media()` lists `DIDX` entries, including prefetched fragments. This function saves the selected bytes without transcoding.

```cpp
void extract_media(const wwiser::Root& bank, std::int64_t id, const fs::path& output) {
    for (const auto& entry : wwiser::bank_media(bank)) {
        if (entry.id != id) {
            continue;
        }
        const auto bytes = wwiser::media_bytes(bank, entry);
        if (const auto info = wwiser::read_wem_info(bytes)) {
            std::cout << info->codec() << ' ' << info->channels << " ch, " << info->sample_rate << " Hz\n";
        }
        std::ofstream out(output, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out) {
            throw wwiser::Error("Cannot write media");
        }
        return;
    }
    throw wwiser::Error("Media not found in bank");
}
```

### Replace an embedded WEM and save

For a `Bank` source, supply a complete WEM in a compatible format. `replace_media()` rebuilds `DATA`, updates `DIDX` and adjusts embedded source sizes. This example reopens the output and compares the bytes.

```cpp
std::vector<std::uint8_t> read_wem(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (!input || ec || size == 0 || size > UINT32_MAX) {
        throw wwiser::Error("Cannot open WEM or invalid size");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size()))) {
        throw wwiser::Error("Cannot read WEM");
    }
    return bytes;
}

void replace_wem(const fs::path& input, const fs::path& output, std::int64_t id,
                 const std::vector<std::uint8_t>& wem) {
    auto bank = wwiser::parse_bank_file(input);
    if (bank->error_count() || wem.empty()) {
        throw wwiser::Error("Check bank and replacement data");
    }
    if (!wwiser::replace_media(*bank, id, wem)) {
        throw wwiser::Error("Media not found in bank");
    }
    wwiser::write_bank_file(*bank, output);

    auto saved = wwiser::parse_bank_file(output);
    if (!saved->error_count()) {
        for (const auto& entry : wwiser::bank_media(*saved)) {
            if (entry.id == id && wwiser::media_bytes(*saved, entry) == wem) {
                return;
            }
        }
    }
    throw wwiser::Error("Saved bank failed verification");
}
```

Call `replace_wem("ambient.bnk", "ambient_mod.bnk", 12345, read_wem("new.wem"));` with an ID from `bank_media()`.

`add_media()` and `remove_media()` change the contents of `DIDX` and `DATA`. To link a new WEM to a source, pass its `AkBankSourceData` node to `set_source_media()`.

```cpp
void add_embedded(wwiser::Root& bank, wwiser::Object& source, std::int64_t new_id,
                  std::span<const std::uint8_t> wem) {
    if (wem.empty() || !wwiser::add_media(bank, new_id, wem)) {
        throw wwiser::Error("Empty WEM or duplicate ID");
    }
    wwiser::set_source_media(source, new_id, wwiser::MediaStorage::Bank, wem.size());
}
```

### Music duration

If a track changes length, apply the edits before saving. Supply all affected banks and save each modified bank. `seconds()` can return an estimate, so this example requires an exact duration.

```cpp
void update_music(std::span<const wwiser::Root* const> banks, std::int64_t id,
                  std::span<const std::uint8_t> wem) {
    const auto info = wwiser::read_wem_info(wem);
    if (!info || !info->exact_length() || !info->seconds()) {
        throw wwiser::Error("Exact duration unavailable");
    }
    for (const auto& edit : wwiser::music_length_edits(banks, id, *info->seconds() * 1000.0)) {
        wwiser::FieldRef(edit.field).set_value(edit.value);
    }
}
```

### HIRC fields and objects

Look up field names in the XML dump. `find_field()` searches a subtree, `direct_field()` searches immediate children and `find_value()` also finds bit fields. Choose an integer field that preserves the object layout.

```cpp
void set_integer(wwiser::Root& bank, std::int64_t id, std::string_view name, std::int64_t value) {
    auto* object = wwiser::find_hirc_object(bank, id);
    if (!object) {
        throw wwiser::Error("HIRC object not found");
    }
    auto field = wwiser::find_value(*object, name);
    if (!field) {
        throw wwiser::Error("Field not found");
    }
    field.set_value(value);
}
```

`set_value()` checks the value range. Use `set_prop()` and `set_prop_range()` for properties and randomizer ranges, and `insert_item()` and `remove_item()` for list entries.

This example copies a sound within its existing container with a simple `Children` list. The copy shares the original media. For playlist or switch containers, also check their specific lists.

```cpp
void copy_sound(std::unique_ptr<wwiser::Root>& bank, std::int64_t sound_id,
                std::int64_t parent_id, std::int64_t new_id) {
    auto* sound = wwiser::find_hirc_object(*bank, sound_id);
    auto* parent = wwiser::find_hirc_object(*bank, parent_id);
    if (!sound || !parent || wwiser::find_hirc_object(*bank, new_id)) {
        throw wwiser::Error("Missing object or duplicate ID");
    }
    const auto bytes = wwiser::copy_hirc_object(*sound, new_id);
    if (!wwiser::add_child(*parent, new_id)) {
        throw wwiser::Error("Child already listed");
    }
    wwiser::insert_hirc_object(*bank, bytes, parent);
    bank = wwiser::rebuild(*bank);
}
```

Check `references(banks, id)` across related banks before deleting an object. `remove_hirc_object()` removes only the object. `drop_references()` updates supported references in one bank and reports unresolved ones as `ReferenceFix::Kept`. Review them before saving.

```cpp
void remove_object(std::unique_ptr<wwiser::Root>& bank, std::int64_t id) {
    if (!wwiser::find_hirc_object(*bank, id)) {
        throw wwiser::Error("Object not found");
    }
    auto draft = wwiser::rebuild(*bank);
    for (const auto& change : wwiser::drop_references(*draft, id)) {
        if (change.fix == wwiser::ReferenceFix::Kept) {
            throw wwiser::Error("Unresolved reference");
        }
    }
    if (!wwiser::remove_hirc_object(*draft, id)) {
        throw wwiser::Error("Cannot remove object");
    }
    bank = wwiser::rebuild(*draft);
}
```

### PCK packages

Use `Package::read_entries()` to inspect the index and `package.extract("out")` to extract everything. Identify a single entry by table, ID and language. Without a language, `replace()` and `remove()` use the first match.

```cpp
void list_package(const fs::path& file) {
    for (const auto& entry : wwiser::Package::read_entries(file)) {
        std::cout << static_cast<int>(entry.table) << ' ' << entry.id << ' '
                  << entry.language_id << ' ' << entry.size << '\n';
    }
}

void edit_package(const fs::path& input, const fs::path& output, std::uint32_t bank_id,
                  std::uint32_t language, std::int64_t media_id, std::span<const std::uint8_t> wem) {
    auto package = wwiser::Package::open(input);
    const auto table = wwiser::PackageTable::Banks;
    const auto* entry = package.find(table, bank_id, language);
    if (!entry) {
        throw wwiser::Error("Bank not found in package");
    }
    auto bank = wwiser::parse_bank(package.bytes(*entry), std::to_string(bank_id) + ".bnk");
    if (bank->error_count() || wem.empty() || !wwiser::replace_media(*bank, media_id, wem)) {
        throw wwiser::Error("Cannot replace embedded media");
    }
    if (!package.replace(table, bank_id, wwiser::write_bank(*bank), language)) {
        throw wwiser::Error("Cannot replace bank");
    }
    package.save(output);
}
```

For a standalone WEM inside the package, use `package.replace(wwiser::PackageTable::Sounds, id, bytes, language)`. `add()` returns `false` for a duplicate and `remove()` for a missing entry. `languages()` maps language IDs to names. `save()` uses a temporary file.

## Errors, memory and limitations

- `parse_bank_file()` throws `wwiser::Error` if a bank cannot be read. Catch `ReaderError` or `VersionError` for I/O failures or unsupported versions. Errors inside individual objects can remain in the tree. Check `bank->error_count()` before editing.
- `Parser::parse_banks()` skips unreadable banks and reports them through the `Logger`. Check that every required bank loaded.
- `parse_bank_file()` keeps `DATA` on disk when possible. Call `bank->reader().load_from_disk()` before replacing the input file if you will keep using the tree.
- `Package::open()` reads the header and loads entries on demand. `check_source()` checks file size and modification time. Use `Package::load()` or `package.load_from_disk()` to keep the whole package in memory.
- A `Root` owns its tree nodes. After `bank = wwiser::rebuild(*bank)`, look up objects and fields again and recreate the `Hierarchy`. Pointers from `parser.banks()` remain valid while the corresponding banks are loaded in the `Parser`.
- The library reads WEM headers and edits bytes. Audio encoding and decoding require separate tools.

## Tools

- `wwiser-dump [-o out.xml] [-nl wwnames.txt] [-nd wwnames.db3] <bank>...` dumps banks to XML.
  Name files are taken from next to the banks; `wwnames.txt` and `wwnames.db3` also from the working
  and program folders.
- `wwiser-pck [-o dir] <package.pck>...` lists packages. With `-o` it extracts them into
  `dir/<package name>/`.

```sh
wwiser-dump -o Init.xml Init.bnk
wwiser-pck music.pck
wwiser-pck -o out music.pck
```

## Building

Requires CMake 3.25+ and a C++20 compiler with `std::format`; the `gcc` presets also need Ninja.
Tested with MinGW and MSVC on Windows x64 and GCC 13.3 on Linux x86-64.

Run `build.cmd` to choose a build. Enter selects Windows GCC Release. Linux builds from Windows use
the default WSL distribution. On Linux, run `sh build.sh [release|debug|package]` with GCC, Ninja
and GNU tar. The Linux x86-64 release is built on Ubuntu 24.04.

| Windows command | Build |
|---|---|
| `build.cmd gcc` | Windows GCC (MinGW) |
| `build.cmd msvc` | Windows MSVC (Visual Studio 2026 x64) |
| `build.cmd linux` | Linux GCC via WSL |
| `build.cmd all` | All three Release builds |
| `build.cmd package` | All three release archives and SHA256SUMS.txt |

For a single target, append `debug` or `package` to select a Debug build or a release archive.
Local builds install to `build/install/<release|debug>/<windows-gcc|windows-msvc|linux-gcc>/`.
Archives in `dist/` come from a clean Release install. Linux tools have no `.exe` extension.

```
LICENSE                 MIT license
include/wwiser/*.h      headers
lib/libwwiser.a         library (wwiser.lib with MSVC)
lib/cmake/wwiser/       for find_package(wwiser)
bin/wwiser-dump.exe     XML dump of banks
bin/wwiser-pck.exe      .pck listing and extraction
```

## Tests

`test.cmd` or `test.sh` builds and runs the GCC tests. Arguments go to `ctest`
(`test.cmd -R package`). To run the tests manually, use the `gcc-release` preset:

```
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release
```

Tests build with GCC only and fetch Catch2 through FetchContent. Game banks aren't in the repository:
tests that need them look in `testdata/` and are skipped when it is empty.

## Origin and license

wwiserlib is a C++ port, with fixes, of the [wwiser](https://github.com/bnnm/wwiser) parser by bnnm,
commit [`6d4b5bf`](https://github.com/bnnm/wwiser/commit/6d4b5bfb45afc52cda9d68fbbe0cbd97de0e26a3)
(2026-11-04). The bank format research is wwiser's. Field and object names are kept, so dumps match
wwiser's. Differences:

- since v146, RTPC and state parameter ids are AkPropIDs (wwiser uses the v135 table there, shifting every id);
- `SoundbanksInfo.json` is read object by object rather than line by line, so bank and event names don't mix up;
- everything beyond parsing, dumps and names is new: links, writing, editing, `.pck`.

wwiserlib's code is released under the [MIT](LICENSE) license. wwiser has no license; its rights belong
to its author. If the author of wwiser objects to this port, please reach out through the issues.
