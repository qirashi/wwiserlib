#include "sample_banks.h"
#include "testdata_files.h"
#include "tree_helpers.h"

using namespace wwiser;

TEST_CASE("an unedited bank is written back unchanged") {
    const auto bank = event_to_media_bank();
    const auto root = parse(bank);
    REQUIRE(root->error_count() == 0);

    WriteStats stats;
    CHECK(write_bank(*root, &stats) == bank.data());
    CHECK(stats.uncovered_bytes == 0);
}

TEST_CASE("skipped data keeps its bytes") {
    BankBuilder hirc;
    hirc.u32(1);
    hirc.u8(0x30).u32(6).u32(1234).u16(0xBEEF);  // unknown HIRC type: kept as a skip

    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("HIRC", hirc);
    const auto root = parse(bank);
    REQUIRE(root->skip_count() == 1);

    WriteStats stats;
    CHECK(write_bank(*root, &stats) == bank.data());
    CHECK(stats.uncovered_bytes == 0);
}

TEST_CASE("testdata banks are written back byte for byte", "[testdata]") {
    const auto banks = testdata_files(".bnk");
    if (banks.empty()) {
        SKIP("no banks in " << WWISER_TESTDATA_DIR);
    }
    for (const auto& file : banks) {
        INFO(path_to_utf8(file));
        const auto root = parse_bank_file(file);
        WriteStats stats;
        const auto bytes = write_bank(*root, &stats);
        CHECK(bytes == read_bytes(file));
        CHECK(stats.uncovered_bytes == 0);
    }
}
