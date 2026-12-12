#pragma once

#include <wwiser/parser.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <vector>

// Files from testdata/ (not in git) for tests tagged [testdata].

inline std::filesystem::path testdata_dir() {
    return wwiser::utf8_to_path(WWISER_TESTDATA_DIR);
}

inline std::filesystem::path game_testdata_dir() {
    return testdata_dir() / "game";
}

// All files with that extension under dir, sorted.
inline std::vector<std::filesystem::path> testdata_files(std::string_view extension,
                                                         const std::filesystem::path& dir = testdata_dir()) {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    if (!fs::is_directory(dir)) {
        return files;
    }
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == extension) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}

inline std::vector<std::uint8_t> read_bytes(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
