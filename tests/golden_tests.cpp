// Compares dumps of real banks with dumps made by the Python wwiser.
//
// testdata/ (not in git) holds banks and their reference dumps side by side:
// `<name>.bnk` and `<name>.bnk.xml`, as written by `wwiser.py -d xml <name>.bnk`.
// Companion files (SoundbanksInfo.json, wwnames.txt...) next to the banks are
// loaded by both, so names are compared too. Banks without a reference dump
// are ignored.

#include <wwiser/wwiser.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

// The bank path in <root> depends on how wwiser was called.
std::string strip_root_path(std::string line) {
    constexpr std::string_view kPrefix = " path=\"";
    if (!line.starts_with("<root ")) {
        return line;
    }
    const auto start = line.find(kPrefix);
    const auto end = start == std::string::npos ? start : line.find('"', start + kPrefix.size());
    if (end != std::string::npos) {
        line.erase(start, end + 1 - start);
    }
    return line;
}

std::vector<std::string> normalized_lines(std::istream& in) {
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        lines.push_back(strip_root_path(std::move(line)));
    }
    return lines;
}

std::vector<std::string> expected_dump(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    REQUIRE(in);
    return normalized_lines(in);
}

std::vector<std::string> actual_dump(const fs::path& bank) {
    const auto root = wwiser::parse_bank_file(bank);
    const wwiser::Root* banks[] = {root.get()};
    auto names = std::make_shared<wwiser::Names>();
    names->load_for_banks(banks);
    names->load_database(bank.parent_path() / "wwnames.db3");  // wwiser ran in the bank folder
    root->set_names(std::move(names));

    std::stringstream out;
    wwiser::write_xml(banks, out);
    return normalized_lines(out);
}

std::optional<std::string> first_difference(const std::vector<std::string>& expected,
                                            const std::vector<std::string>& actual) {
    const auto common = std::min(expected.size(), actual.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (expected[i] != actual[i]) {
            return std::format("line {}\n  wwiser:    {}\n  wwiserlib: {}", i + 1, expected[i], actual[i]);
        }
    }
    if (expected.size() != actual.size()) {
        return std::format("{} lines in wwiser, {} in wwiserlib", expected.size(), actual.size());
    }
    return std::nullopt;
}

std::vector<fs::path> banks_with_reference(const fs::path& dir) {
    std::vector<fs::path> banks;
    if (!fs::is_directory(dir)) {
        return banks;
    }
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        const fs::path& file = entry.path();
        if (entry.is_regular_file() && file.extension() == ".bnk" && fs::exists(fs::path(file) += ".xml")) {
            banks.push_back(file);
        }
    }
    std::ranges::sort(banks);
    return banks;
}

}  // namespace

TEST_CASE("dumps of testdata banks match wwiser", "[golden]") {
    const fs::path dir = wwiser::utf8_to_path(WWISER_TESTDATA_DIR);
    const auto banks = banks_with_reference(dir);
    if (banks.empty()) {
        SKIP("no banks with reference dumps in " << WWISER_TESTDATA_DIR);
    }

    for (const auto& bank : banks) {
        const auto name = wwiser::path_to_utf8(fs::relative(bank, dir));
        try {
            const auto difference = first_difference(expected_dump(fs::path(bank) += ".xml"), actual_dump(bank));
            if (difference) {
                FAIL_CHECK(name << ": " << *difference);
            }
        } catch (const std::exception& e) {
            FAIL_CHECK(name << ": " << e.what());
        }
    }
    SUCCEED(banks.size() << " banks compared");
}
