// Lists and extracts Wwise file packages (.pck).
//   wwiser-pck [-o dir] <package.pck>...
// Without -o prints the entries; with -o writes them to dir/<package name>/.

#include <wwiser/wwiser.h>

#include <exception>
#include <filesystem>
#include <iostream>
#include <string_view>
#include <vector>

namespace {

struct Options {
    std::vector<std::filesystem::path> packages;
    std::filesystem::path output;
};

void print_usage() {
    std::cerr << "usage: wwiser-pck [-o dir] <package.pck>...\n";
}

bool parse_arguments(const std::vector<std::filesystem::path>& args, Options& options) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-o") {
            if (i + 1 >= args.size()) {
                return false;
            }
            options.output = args[++i];
        } else {
            options.packages.push_back(args[i]);
        }
    }
    return !options.packages.empty();
}

std::string_view table_name(wwiser::PackageTable table) {
    switch (table) {
        case wwiser::PackageTable::Banks: return "bank";
        case wwiser::PackageTable::Sounds: return "sound";
        case wwiser::PackageTable::Externals: return "external";
    }
    return "?";
}

void print_package(const wwiser::Package& package) {
    for (const auto& [id, name] : package.languages()) {
        std::cout << "  language " << id << ": " << name << '\n';
    }
    for (const wwiser::PackageEntry& entry : package.entries()) {
        std::cout << "  " << table_name(entry.table) << ' ' << entry.id << "  lang " << entry.language_id << "  offset "
                  << entry.offset << "  size " << entry.size << '\n';
    }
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

    int failed = 0;
    for (const auto& file : options.packages) {
        try {
            const auto package = wwiser::Package::load(file);
            std::cout << wwiser::path_to_utf8(file) << ": " << package.entries().size() << " files\n";
            if (options.output.empty()) {
                print_package(package);
                continue;
            }
            const auto dir = options.output / file.stem();
            const auto count = package.extract(dir);
            std::cout << "  extracted " << count << " files to " << wwiser::path_to_utf8(dir) << '\n';
        } catch (const std::exception& e) {
            std::cerr << "error: " << wwiser::path_to_utf8(file) << ": " << e.what() << '\n';
            ++failed;
        }
    }
    return failed == 0 ? 0 : 1;
}
