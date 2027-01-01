# wwiserlib

**English** | [Русский](README.ru.md)

A C++20 library for Wwise SoundBanks (`.bnk`) and file packages (`.pck`). No dependencies beyond the standard library.

- Parses a bank into a tree of every field: name, type, offset, size, value.
- Dumps banks to XML in the `wwiser -d xml` format.
- Resolves names from companion files: `SoundbanksInfo.xml/.json`, `<bank>.xml/.json/.txt`,
  `Wwise_IDs.h`, `wwnames.txt`, `wwnames.db3`.
- Links objects: event → actions → containers → sounds → `.wem`.
- Writes the tree back to a byte-identical `.bnk`, recomputing sizes.
- Edits banks: field values, properties, adding, copying and removing HIRC objects, list items
  and `.wem` files, music lengths for a new `.wem`.
- Reads, extracts and writes `.pck`: replacing, adding and removing banks and `.wem` files. Large
  packages are read from disk on demand.
- Finds banks and events through SoundbanksInfo without parsing the banks.

Bank versions from v26 (Wwise 2007) to v172 (Wwise 2025.1). Checked on real games: v135
(World of Tanks Blitz) and v150 (World of Tanks); other versions are ported from wwiser's code.

## Building

Requires CMake 3.25+ and a C++20 compiler with `std::format`; the `gcc` presets also need Ninja.
Checked with GCC (MinGW) and MSVC (Visual Studio 2026) on Windows.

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
Packages in `dist/` contain the same files from a clean Release install.

```
LICENSE                 MIT license
include/wwiser/*.h      headers
lib/libwwiser.a         library (wwiser.lib with MSVC)
lib/cmake/wwiser/       for find_package(wwiser)
bin/wwiser-dump.exe     XML dump of banks
bin/wwiser-pck.exe      .pck listing and extraction
```

`test.cmd` or `test.sh` builds and runs the GCC tests. Arguments go to `ctest`
(`test.cmd -R package`). By hand, use the `gcc`, `gcc-release` and `msvc` presets:

```
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release
```

Tests build with GCC only and fetch Catch2 through FetchContent. Game banks aren't in the repository:
tests that need them look in `testdata/` and are skipped when it is empty. Use the package for your compiler and platform
or build from source with `add_subdirectory`.

## Usage

```cmake
add_subdirectory(external/wwiserlib)
# or: find_package(wwiser REQUIRED) with -DCMAKE_PREFIX_PATH=<path>/build/install/release/windows-gcc
target_link_libraries(app PRIVATE wwiser::wwiser)
```

```cpp
#include <wwiser/wwiser.h>

auto bank = wwiser::parse_bank_file("Init.bnk");
for (const auto& chunk : bank->children()) {
    // chunk->name(), chunk->attributes(), chunk->children() ...
}
```

Names and links:

```cpp
wwiser::Parser parser;
parser.parse_banks(files);
const auto banks = parser.banks();

auto names = std::make_shared<wwiser::Names>();
names->load_for_banks(banks);         // SoundbanksInfo, wwnames.txt... next to the banks
names->load_database("wwnames.db3");  // optional shared names database
parser.set_names(names);

// big games: the report's .json instead of .xml (twice as fast), JSON strings unescaped
auto fast = std::make_shared<wwiser::Names>();
fast->set_unescape_json(true);
fast->load_for_banks(banks, {}, {.json_over_xml = true});

const wwiser::Hierarchy hierarchy(banks);
for (const wwiser::Object* event : hierarchy.events()) {
    for (const wwiser::MediaRef& ref : hierarchy.media(*event)) {
        if (const auto wem = hierarchy.find_media(ref.source_id)) {
            // wem->bytes(): the .wem from DATA
        }
    }
}
```

Editing and writing:

```cpp
auto bank = wwiser::parse_bank_file("ambient.bnk");

// replacing a .wem: DATA is rebuilt with the bank's alignment, DIDX and uInMemoryMediaSize are updated
wwiser::replace_media(*bank, wem_id, new_wem_bytes);

// a field of a HIRC object
wwiser::Object* sound = wwiser::find_hirc_object(*bank, sound_id);
wwiser::find_field(*sound, "DirectParentID")->set_value(std::int64_t{parent_id});

// a copy of the sound with a new id before its container (Wwise writes children before parents)
wwiser::Object* container = wwiser::find_hirc_object(*bank, container_id);
wwiser::insert_hirc_object(*bank, wwiser::copy_hirc_object(*sound, new_id), container);
wwiser::add_child(*container, new_id);
wwiser::add_media(*bank, new_wem_id, wem_bytes);
wwiser::remove_hirc_object(*bank, old_id);

bank = wwiser::rebuild(*bank);  // added data shows up in the tree
wwiser::write_bank_file(*bank, "ambient_mod.bnk");  // chunk and object sizes are recomputed
```

`set_value` checks that the value fits the field type. Counters (`NumReleasableHircItem`,
`ulNumChilds`, `cProps`, list counts) are updated at once, sizes on write. `drop_references` clears
references to a removed object. Other lists have `insert_item` and `remove_item`.

Packages:

```cpp
auto package = wwiser::Package::open("music.pck");  // only the header is kept in memory
for (const wwiser::PackageEntry& entry : package.entries()) {
    // entry.table (Banks / Sounds / Externals), entry.id, entry.language_id, package.bytes(entry)
}
package.extract("out");  // out/<id>.bnk, out/<language>/<id>.wem
package.replace(wwiser::PackageTable::Banks, bank_id, wwiser::write_bank(*bank));
package.add(wwiser::PackageTable::Sounds, new_wem_id, new_wem_bytes);  // language 0 (sfx)
package.remove(wwiser::PackageTable::Sounds, old_wem_id);
package.save("music.pck");  // over itself too, through a temporary file
```

Banks and events from SoundbanksInfo, to find which bank to open:

```cpp
for (const wwiser::InfoBank& bank : wwiser::read_info_banks("SoundbanksInfo.json")) {  // or .xml
    // bank.name, bank.path, bank.language, bank.events[i].id / .name
}
```

## Tools

- `wwiser-dump [-o out.xml] [-nl wwnames.txt] [-nd wwnames.db3] <bank>...` dumps banks to XML.
  Name files are taken from next to the banks; `wwnames.txt` and `wwnames.db3` also from the working
  and program folders.
- `wwiser-pck [-o dir] <package.pck>...` lists packages; with `-o` it extracts them into
  `dir/<package name>/`.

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
