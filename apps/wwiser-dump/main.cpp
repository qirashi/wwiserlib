// Dumps banks to XML in the same format as `wwiser -d xml`.
//   wwiser-dump [-o out.xml] [-nl wwnames.txt] [-nd wwnames.db3] <bank>...
// Names are loaded from companion files next to the banks.

#include <wwiser/wwiser.h>

#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace {

struct Options {
    std::vector<std::filesystem::path> banks;
    std::filesystem::path output;
    std::vector<std::filesystem::path> name_lists;
    std::filesystem::path name_db = "wwnames.db3";
};

void print_usage() {
    std::cerr << "usage: wwiser-dump [-o out.xml] [-nl wwnames.txt] <bank>...\n";
}

std::string_view level_name(wwiser::LogLevel level) {
    switch (level) {
        case wwiser::LogLevel::Debug: return "debug";
        case wwiser::LogLevel::Info: return "info";
        case wwiser::LogLevel::Warning: return "warning";
        case wwiser::LogLevel::Error: return "error";
    }
    return "log";
}

bool parse_arguments(const std::vector<std::filesystem::path>& args, Options& options) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-o") {
            if (i + 1 >= args.size()) {
                return false;
            }
            options.output = args[++i];
        } else if (args[i] == "-nl") {
            if (i + 1 >= args.size()) {
                return false;
            }
            options.name_lists.push_back(args[++i]);
        } else if (args[i] == "-nd") {
            if (i + 1 >= args.size()) {
                return false;
            }
            options.name_db = args[++i];
        } else {
            options.banks.push_back(args[i]);
        }
    }
    if (options.banks.empty()) {
        return false;
    }
    if (options.output.empty()) {
        // the dump is named after the only bank, or "banks" for several
        options.output = options.banks.size() == 1 ? std::filesystem::path(options.banks[0]) += ".xml"
                                                   : std::filesystem::path("banks.xml");
    }
    return true;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    const std::vector<std::filesystem::path> args(argv + 1, argv + argc);
    Options options;
    if (!parse_arguments(args, options)) {
        print_usage();
        return 2;
    }
    // wwnames.txt is also read from the working and program folders
    options.name_lists.push_back("wwnames.txt");
    options.name_lists.push_back(std::filesystem::path(argv[0]).parent_path() / "wwnames.txt");

    try {
        const wwiser::Logger logger = [](wwiser::LogLevel level, std::string_view message) {
            std::cerr << level_name(level) << ": " << message << '\n';
        };
        wwiser::Parser parser(logger);
        parser.parse_banks(options.banks);
        const auto banks = parser.banks();
        if (banks.empty()) {
            std::cerr << "no banks loaded\n";
            return 1;
        }

        auto names = std::make_shared<wwiser::Names>(logger);
        names->load_for_banks(banks, options.name_lists);
        // the database is taken from the working folder, else the program folder
        const auto program_db = std::filesystem::path(argv[0]).parent_path() / options.name_db;
        names->load_database(std::filesystem::is_regular_file(options.name_db) ? options.name_db : program_db);
        parser.set_names(std::move(names));

        wwiser::write_xml_file(banks, options.output);
        std::cerr << "written " << wwiser::path_to_utf8(options.output) << '\n';
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
