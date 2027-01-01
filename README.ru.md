# wwiserlib

[English](README.md) | **Русский**

Библиотека C++20 для банков Wwise (`.bnk`) и пакетов (`.pck`). Без зависимостей, кроме стандартной библиотеки.

- Разбирает банк в дерево всех полей: имя, тип, смещение, размер, значение.
- Пишет дамп в XML в формате `wwiser -d xml`.
- Подставляет имена из сопутствующих файлов: `SoundbanksInfo.xml/.json`, `<bank>.xml/.json/.txt`,
  `Wwise_IDs.h`, `wwnames.txt`, `wwnames.db3`.
- Строит связи объектов: событие → действия → контейнеры → звуки → `.wem`.
- Записывает дерево обратно в `.bnk` байт в байт и пересчитывает размеры.
- Правит банки: значения полей, свойства, добавление, копирование и удаление объектов HIRC,
  элементов списков и `.wem`, длина музыки под новый `.wem`.
- Читает, извлекает и пишет `.pck`: замена, добавление и удаление банков и `.wem`. Большой пакет
  читается с диска по требованию.
- Находит банки и события по SoundbanksInfo, не разбирая банки.

Версии банков — от v26 (Wwise 2007) до v172 (Wwise 2025.1). На реальных играх проверены v135
(World of Tanks Blitz) и v150 (World of Tanks), остальные версии перенесены по коду wwiser.

## Сборка

Нужны CMake 3.25+ и компилятор C++20 с `std::format`; для пресетов `gcc` — ещё Ninja.
Проверено на GCC (MinGW) и MSVC (Visual Studio 2026) под Windows.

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
В архивы в `dist/` входят те же файлы из чистой установки Release.

```
LICENSE                 лицензия MIT
include/wwiser/*.h      заголовки
lib/libwwiser.a         библиотека (wwiser.lib для MSVC)
lib/cmake/wwiser/       для find_package(wwiser)
bin/wwiser-dump.exe     дамп банков в XML
bin/wwiser-pck.exe      список и извлечение .pck
```

`test.cmd` или `test.sh` собирает и запускает тесты с GCC. Аргументы передаются в `ctest`
(`test.cmd -R package`). Вручную — пресеты `gcc`, `gcc-release` и `msvc`:

```
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release
```

Тесты собираются только на GCC и скачивают Catch2 через FetchContent. Банков игр в репозитории нет:
тесты, которым они нужны, ищут их в `testdata/` и пропускаются, если папка пуста. Выберите архив для своей платформы и компилятора
или подключите исходники через `add_subdirectory`.

## Использование

```cmake
add_subdirectory(external/wwiserlib)
# или: find_package(wwiser REQUIRED) с -DCMAKE_PREFIX_PATH=<путь>/build/install/release/windows-gcc
target_link_libraries(app PRIVATE wwiser::wwiser)
```

```cpp
#include <wwiser/wwiser.h>

auto bank = wwiser::parse_bank_file("Init.bnk");
for (const auto& chunk : bank->children()) {
    // chunk->name(), chunk->attributes(), chunk->children() ...
}
```

Имена и связи:

```cpp
wwiser::Parser parser;
parser.parse_banks(files);
const auto banks = parser.banks();

auto names = std::make_shared<wwiser::Names>();
names->load_for_banks(banks);         // SoundbanksInfo, wwnames.txt... рядом с банками
names->load_database("wwnames.db3");  // по желанию: общая база имён
parser.set_names(names);

// большая игра: .json отчёта вместо .xml (вдвое быстрее), строки JSON без экранирования
auto fast = std::make_shared<wwiser::Names>();
fast->set_unescape_json(true);
fast->load_for_banks(banks, {}, {.json_over_xml = true});

const wwiser::Hierarchy hierarchy(banks);
for (const wwiser::Object* event : hierarchy.events()) {
    for (const wwiser::MediaRef& ref : hierarchy.media(*event)) {
        if (const auto wem = hierarchy.find_media(ref.source_id)) {
            // wem->bytes(): .wem из DATA
        }
    }
}
```

Правка и запись:

```cpp
auto bank = wwiser::parse_bank_file("ambient.bnk");

// замена .wem: DATA пересобирается с выравниванием банка, DIDX и uInMemoryMediaSize обновляются
wwiser::replace_media(*bank, wem_id, new_wem_bytes);

// значение поля объекта HIRC
wwiser::Object* sound = wwiser::find_hirc_object(*bank, sound_id);
wwiser::find_field(*sound, "DirectParentID")->set_value(std::int64_t{parent_id});

// копия звука с новым id перед контейнером (Wwise пишет детей раньше родителей)
wwiser::Object* container = wwiser::find_hirc_object(*bank, container_id);
wwiser::insert_hirc_object(*bank, wwiser::copy_hirc_object(*sound, new_id), container);
wwiser::add_child(*container, new_id);
wwiser::add_media(*bank, new_wem_id, wem_bytes);
wwiser::remove_hirc_object(*bank, old_id);

bank = wwiser::rebuild(*bank);  // добавленное появляется в дереве
wwiser::write_bank_file(*bank, "ambient_mod.bnk");  // размеры чанков и объектов пересчитываются
```

`set_value` проверяет, что значение помещается в тип поля. Счётчики (`NumReleasableHircItem`,
`ulNumChilds`, `cProps`, счётчики списков) обновляются сразу, размеры — при записи. Ссылки на
удалённый объект убирает `drop_references`. Для других списков есть `insert_item` и `remove_item`.

Пакеты:

```cpp
auto package = wwiser::Package::open("music.pck");  // в памяти только заголовок
for (const wwiser::PackageEntry& entry : package.entries()) {
    // entry.table (Banks / Sounds / Externals), entry.id, entry.language_id, package.bytes(entry)
}
package.extract("out");  // out/<id>.bnk, out/<язык>/<id>.wem
package.replace(wwiser::PackageTable::Banks, bank_id, wwiser::write_bank(*bank));
package.add(wwiser::PackageTable::Sounds, new_wem_id, new_wem_bytes);  // язык 0 (sfx)
package.remove(wwiser::PackageTable::Sounds, old_wem_id);
package.save("music.pck");  // и поверх самого себя: через временный файл
```

Банки и события из SoundbanksInfo, чтобы найти, какой банк открыть:

```cpp
for (const wwiser::InfoBank& bank : wwiser::read_info_banks("SoundbanksInfo.json")) {  // или .xml
    // bank.name, bank.path, bank.language, bank.events[i].id / .name
}
```

## Утилиты

- `wwiser-dump [-o out.xml] [-nl wwnames.txt] [-nd wwnames.db3] <bank>...` пишет дамп в XML.
  Файлы имён берёт рядом с банками, `wwnames.txt` и `wwnames.db3` — ещё из рабочей папки
  и папки программы.
- `wwiser-pck [-o dir] <package.pck>...` показывает содержимое пакетов, с `-o` извлекает их
  в `dir/<имя пакета>/`.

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
