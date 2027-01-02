# wwiserlib

**Русский** | [English](README.en.md)

Библиотека C++20 для банков Wwise (`.bnk`) и пакетов (`.pck`). Без зависимостей, кроме стандартной библиотеки.

- Разбирает банк в дерево всех полей: имя, тип, смещение, размер, значение.
- Пишет дамп в XML в формате `wwiser -d xml`.
- Подставляет имена из сопутствующих файлов: `SoundbanksInfo.xml/.json`, `<bank>.xml/.json/.txt`,
  `PluginInfo.xml/.json`, `Wwise_IDs.h`, `wwnames.txt`, `wwnames.db3`.
- Строит связи объектов: событие → действия → контейнеры → звуки → `.wem`.
- Записывает дерево обратно в `.bnk` байт в байт и пересчитывает размеры.
- Правит банки: значения полей, свойства, добавление, копирование и удаление объектов HIRC,
  элементов списков и `.wem`, длина музыки под новый `.wem`.
- Читает, извлекает и пишет `.pck`: замена, добавление и удаление банков и `.wem`. Большой пакет
  читается с диска по требованию.
- Находит банки и события по SoundbanksInfo, не разбирая банки.

Версии банков — от v26 (Wwise 2007) до v176 (Wwise 2026.1). На реальных играх проверены v46
(Limbo), v135 (World of Tanks Blitz), v140 (Atomic Heart, The Callisto Protocol) и v150 (World
of Tanks); также проверены сгенерированные банки v145, v154, v172 и v176, остальные версии
перенесены по коду wwiser.

[Быстрый старт](#быстрый-старт) · [Примеры](#примеры-работы-с-библиотекой) · [Утилиты](#утилиты) · [Сборка](#сборка) · [Тестирование](#тестирование)

## Быстрый старт

Скачайте архив для своей ОС и компилятора из [релизов](https://github.com/qirashi/wwiserlib/releases). Распакуйте его и укажите в `CMAKE_PREFIX_PATH` каталог, в котором лежат `include/` и `lib/`. Для примера нужны CMake 3.25+ и C++20 с `std::format`.

Создайте `CMakeLists.txt` и `main.cpp` в одной папке. Название пакета CMake — `wwiser`.

```cmake
cmake_minimum_required(VERSION 3.25)
project(bank_info LANGUAGES CXX)

find_package(wwiser 2 CONFIG REQUIRED)
add_executable(bank_info main.cpp)
target_link_libraries(bank_info PRIVATE wwiser::wwiser)
```

Если исходники библиотеки лежат в `external/wwiserlib`, замените строку `find_package(...)` на `add_subdirectory(external/wwiserlib)`. В этом случае `CMAKE_PREFIX_PATH` можно опустить.

Программа выводит версию банка и список чанков. Вторым аргументом можно указать путь для XML-дампа.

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

Пример для GCC с Ninja. Замените `path/to/wwiserlib` на абсолютный путь к распакованному пакету. В Windows запускайте `build/bank_info.exe`.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DCMAKE_PREFIX_PATH="path/to/wwiserlib"
cmake --build build
./build/bank_info Init.bnk Init.xml
```

Для MSVC и Visual Studio 2026 используйте отдельный каталог сборки.

```bat
cmake -S . -B build-vs -G "Visual Studio 18 2026" -A x64 -DCMAKE_PREFIX_PATH="C:/sdk/wwiserlib"
cmake --build build-vs --config Release
build-vs\Release\bank_info.exe Init.bnk Init.xml
```

## Примеры работы с библиотекой

Функции ниже можно вставить перед `main()` из примера выше. Для записи выбирайте отдельный выходной файл. ID объектов, медиа и языков берите из своих банков и отчётов.

[События](#поиск-банка-по-событию) · [Связи](#несколько-банков-имена-и-связи) · [Метаданные](#метаданные-wwise) · [Извлечение WEM](#извлечение-и-проверка-wem) · [Замена WEM](#замена-встроенного-wem-и-сохранение) · [Музыка](#длительность-музыки) · [HIRC](#поля-и-объекты-hirc) · [PCK](#пакеты-pck)

### Поиск банка по событию

`read_info_banks()` читает `SoundbanksInfo.json`, `SoundbanksInfo.xml` и отчёты отдельных банков. Сами `.bnk` для поиска не нужны.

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

### Несколько банков, имена и связи

Загрузите вместе банки событий и звуков. `Hierarchy` прослеживает связи от события через действия и контейнеры до источников. `source_id` — ID медиа, который может отличаться от ID объекта `CAkSound`.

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

Пример вызова — `list_events({"Events.bnk", "Sounds.bnk"}, "wwnames.db3");`. База имён необязательна. При `json_over_xml = true` имена берутся из JSON, а недостающие пути объектов дополняются из XML. Для озвучки замените `SFX` на название языка из отчёта.

### Метаданные Wwise

`Names::load_for_banks()` ищет сопутствующие отчёты автоматически. Для отдельного файла используйте `load_soundbanks_json()`, `load_soundbanks_xml()` или `load_plugin_info()`.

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

В `group_values()` передайте `true` для State и `false` для Switch. `rows()` возвращает все записи имён. `has_source_wav(id)` учитывает и конфликтующие пути, поэтому `source_wav()` может вернуть пустую строку. `add_source_wav(id, "fx/hit.wav", "SFX")` добавляет путь без создания `NameRow`.

### Извлечение и проверка WEM

Проверьте `MediaRef::storage` у нужного источника. От этого зависит, где искать звук и какие байты заменять.

| `MediaStorage` | Где искать звук |
|---|---|
| `Bank` | Весь WEM в чанке `DATA` банка. |
| `Prefetch` | В банке только начало WEM. Обновите также потоковый файл. |
| `Streamed` | Внешний файл или запись в `.pck`. |

`bank_media()` перечисляет записи `DIDX`, включая фрагменты Prefetch. Функция сохраняет байты выбранной записи без перекодирования.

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

### Замена встроенного WEM и сохранение

Для источника `Bank` передайте готовый WEM в совместимом формате. `replace_media()` пересобирает `DATA`, обновляет `DIDX` и размеры встроенных источников. Пример повторно открывает результат и сравнивает байты.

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

Пример вызова — `replace_wem("ambient.bnk", "ambient_mod.bnk", 12345, read_wem("new.wem"));`. Подставьте ID из `bank_media()`.

`add_media()` и `remove_media()` меняют состав `DIDX` и `DATA`. Чтобы привязать новый WEM к источнику, передайте узел `AkBankSourceData` в `set_source_media()`.

```cpp
void add_embedded(wwiser::Root& bank, wwiser::Object& source, std::int64_t new_id,
                  std::span<const std::uint8_t> wem) {
    if (wem.empty() || !wwiser::add_media(bank, new_id, wem)) {
        throw wwiser::Error("Empty WEM or duplicate ID");
    }
    wwiser::set_source_media(source, new_id, wwiser::MediaStorage::Bank, wem.size());
}
```

### Длительность музыки

Если изменилась длина трека, примените правки до сохранения. Передайте все затронутые банки и сохраните каждый изменённый банк. `seconds()` может вернуть оценку, поэтому в примере используются только точные значения.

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

### Поля и объекты HIRC

Имена полей можно посмотреть в XML-дампе. `find_field()` ищет по всему поддереву, `direct_field()` — только среди прямых потомков. `find_value()` учитывает и отдельные биты. Для примера выберите целочисленное поле, которое не меняет структуру объекта.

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

`set_value()` проверяет диапазон значения. Для свойств и диапазонов рандомизации есть `set_prop()` и `set_prop_range()`, для элементов списков — `insert_item()` и `remove_item()`.

Пример копирует звук внутри его текущего контейнера с простым списком `Children`. Копия ссылается на тот же источник. Для контейнеров с плейлистами или переключателями проверьте также их собственные списки.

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

Перед удалением проверьте `references(banks, id)` во всех связанных банках. `remove_hirc_object()` удаляет только объект. `drop_references()` исправляет поддерживаемые ссылки в одном банке и помечает оставшиеся как `ReferenceFix::Kept`. Проверьте их перед записью.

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

### Пакеты PCK

`Package::read_entries()` позволяет посмотреть оглавление. Для извлечения всех файлов вызовите `package.extract("out")`. Для одной записи используйте таблицу, ID и язык. Без языка `replace()` и `remove()` выбирают первое совпадение.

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

Для отдельного WEM внутри пакета используйте `package.replace(wwiser::PackageTable::Sounds, id, bytes, language)`. `add()` и `remove()` возвращают `false` при дубликате или отсутствии записи соответственно. Названия языков доступны через `languages()`. `save()` пишет через временный файл.

## Ошибки, память и ограничения

- `parse_bank_file()` выбрасывает `wwiser::Error`, если банк нельзя прочитать. Для ошибок ввода и неподдерживаемой версии есть `ReaderError` и `VersionError`. Ошибки внутри объектов могут остаться в дереве. Перед правкой проверьте `bank->error_count()`.
- `Parser::parse_banks()` пропускает нечитаемые банки и сообщает о них через `Logger`. Проверьте, что загружены все нужные банки.
- `parse_bank_file()` по возможности оставляет `DATA` на диске. Перед заменой исходного файла вызовите `bank->reader().load_from_disk()`, если продолжите пользоваться этим деревом.
- `Package::open()` загружает заголовок и читает записи по запросу. `check_source()` проверяет размер и время изменения файла. Для работы целиком в памяти используйте `Package::load()` или `package.load_from_disk()`.
- `Root` владеет узлами дерева. После `bank = wwiser::rebuild(*bank)` заново найдите объекты и поля и пересоздайте `Hierarchy`. Указатели из `parser.banks()` действуют, пока соответствующие банки загружены в `Parser`.
- Библиотека читает заголовки WEM и редактирует байты. Для кодирования и декодирования аудио нужны отдельные инструменты.

## Утилиты

- `wwiser-dump [-o out.xml] [-nl wwnames.txt] [-nd wwnames.db3] <bank>...` пишет дамп в XML.
  Файлы имён берёт рядом с банками, `wwnames.txt` и `wwnames.db3` — ещё из рабочей папки
  и папки программы.
- `wwiser-pck [-o dir] <package.pck>...` показывает содержимое пакетов, с `-o` извлекает их
  в `dir/<имя пакета>/`.

```sh
wwiser-dump -o Init.xml Init.bnk
wwiser-pck music.pck
wwiser-pck -o out music.pck
```

## Сборка

Нужны CMake 3.25+ и компилятор C++20 с `std::format`; для пресетов `gcc` — ещё Ninja.
Сборки Windows x64 проверены с MinGW и MSVC, Linux x86-64 — с GCC 13.3.

Запустите `build.cmd` для выбора сборки. Enter выбирает Windows GCC Release. Для Linux из Windows
используется дистрибутив WSL по умолчанию. Под Linux запустите `sh build.sh [release|debug|package]`.
Нужны GCC, Ninja и GNU tar. Релиз для Linux x86-64 собирается на Ubuntu 24.04.

| Команда в Windows | Сборка |
|---|---|
| `build.cmd gcc` | Windows GCC (MinGW) |
| `build.cmd msvc` | Windows MSVC (Visual Studio 2026 x64) |
| `build.cmd linux` | Linux GCC через WSL |
| `build.cmd all` | Все три сборки Release |
| `build.cmd package` | Все три релизных архива и SHA256SUMS.txt |

Для отдельной платформы добавьте `debug` для отладочной сборки или `package` для релизного архива.
Локальные сборки устанавливаются в `build/install/<release|debug>/<windows-gcc|windows-msvc|linux-gcc>/`.
Архивы в `dist/` создаются из чистой установки Release. В Linux утилиты поставляются без расширения `.exe`.

```
LICENSE                 лицензия MIT
include/wwiser/*.h      заголовки
lib/libwwiser.a         библиотека (wwiser.lib для MSVC)
lib/cmake/wwiser/       для find_package(wwiser)
bin/wwiser-dump.exe     дамп банков в XML
bin/wwiser-pck.exe      список и извлечение .pck
```

## Тестирование

`test.cmd` или `test.sh` собирает и запускает тесты с GCC. Аргументы передаются в `ctest`
(`test.cmd -R package`). Для ручного запуска используйте пресет `gcc-release`:

```
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release
```

Тесты собираются только на GCC и скачивают Catch2 через FetchContent. Банков игр в репозитории нет:
тесты, которым они нужны, ищут их в `testdata/` и пропускаются, если папка пуста.

## Основа и лицензия

wwiserlib — исправленный перенос на C++ парсера [wwiser](https://github.com/bnnm/wwiser) от bnnm,
коммит [`6d4b5bf`](https://github.com/bnnm/wwiser/commit/6d4b5bfb45afc52cda9d68fbbe0cbd97de0e26a3)
(2026-11-04). Формат банков исследован в wwiser. Имена полей и объектов сохранены, поэтому дамп
совпадает с дампом wwiser. Отличия:

- с v146 id параметров RTPC и стейтов — это AkPropID (в wwiser здесь таблица v135, все id сдвинуты);
- `SoundbanksInfo.json` читается по объектам, а не по строкам: имена банков и событий не путаются;
- всё, кроме разбора, дампа и имён, своё: связи, запись, правка, `.pck`.

Код wwiserlib распространяется по лицензии [MIT](LICENSE). У wwiser нет лицензии, права на него
принадлежат его автору. Если автор wwiser против этого переноса, свяжитесь с нами через issues.
