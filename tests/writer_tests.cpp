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

namespace {

// A BKHD key as World of Tanks uses it: the tag and the size stay plain.
std::vector<std::uint8_t> header_key(std::uint8_t seed, std::size_t size = 24) {
    std::vector<std::uint8_t> key(size, 0);
    for (std::size_t i = 8; i < key.size(); ++i) {
        key[i] = static_cast<std::uint8_t>(seed + i * 7);
    }
    return key;
}

std::vector<std::uint8_t> xored(std::vector<std::uint8_t> bytes, std::span<const std::uint8_t> key) {
    for (std::size_t i = 0; i < key.size() && i < bytes.size(); ++i) {
        bytes[i] ^= key[i];
    }
    return bytes;
}

std::unique_ptr<Root> parse_with_key(std::vector<std::uint8_t> bytes, std::span<const std::uint8_t> key) {
    const ParseOptions options{.xorpad = std::vector(key.begin(), key.end()), .search_xorpad = false};
    return parse_bank(std::move(bytes), "test.bnk", {}, options);
}

}  // namespace

TEST_CASE("the header can be written with another key") {
    const auto plain = event_to_media_bank();
    const auto key = header_key(0xA5);
    const auto other = header_key(0x3C);
    const auto encrypted = xored(plain.data(), key);

    SECTION("a plain bank is encrypted") {
        const auto root = parse(plain);
        const auto bytes = write_bank(*root, WriteOptions{.xorpad = key});
        CHECK(bytes == encrypted);
        const auto again = parse_with_key(bytes, key);
        CHECK(again->error_count() == 0);
        CHECK(again->version() == 135);
        CHECK(again->id() == root->id());
    }
    SECTION("an encrypted bank is written plain or with another key") {
        const auto root = parse_with_key(encrypted, key);
        REQUIRE(root->error_count() == 0);
        CHECK(write_bank(*root) == encrypted);
        CHECK(write_bank(*root, WriteOptions{.xorpad = key}) == encrypted);
        CHECK(write_bank(*root, WriteOptions{.xorpad = std::span<const std::uint8_t>{}}) == plain.data());
        CHECK(write_bank(*root, WriteOptions{.xorpad = other}) == xored(plain.data(), other));
    }
    SECTION("keys shorter than 24 bytes split header fields cleanly") {
        const auto key14 = header_key(0x51, 14);  // cuts inside dwSoundBankID (12..15)
        const auto key18 = header_key(0x92, 18);  // cuts inside dwLanguageID (16..19)
        const auto plain_root = parse(plain);
        REQUIRE(plain_root->error_count() == 0);

        for (const auto& short_key : {key14, key18}) {
            const auto enc = write_bank(*plain_root, WriteOptions{.xorpad = short_key});
            CHECK(enc == xored(plain.data(), short_key));
            const auto again = parse_with_key(enc, short_key);
            CHECK(again->error_count() == 0);
            CHECK(again->version() == plain_root->version());
            CHECK(again->id() == plain_root->id());
            CHECK(again->lang() == plain_root->lang());
        }

        const auto enc18 = xored(plain.data(), key18);
        const auto root18 = parse_with_key(enc18, key18);
        REQUIRE(root18->error_count() == 0);
        CHECK(write_bank(*root18, WriteOptions{.xorpad = key}) == encrypted);
        CHECK(write_bank(*root18, WriteOptions{.xorpad = key14}) == xored(plain.data(), key14));
        CHECK(write_bank(*root18, WriteOptions{.xorpad = std::span<const std::uint8_t>{}}) == plain.data());

        const auto root24 = parse_with_key(encrypted, key);
        REQUIRE(root24->error_count() == 0);
        CHECK(write_bank(*root24, WriteOptions{.xorpad = key18}) == enc18);
        CHECK(write_bank(*root24, WriteOptions{.xorpad = key14}) == xored(plain.data(), key14));
    }
    SECTION("rekeying a bank with BKHD padding gap crossing the key boundary") {
        BankBuilder bkhd = bank_header_v135(1);
        bkhd.u32(0x11223344).u32(0x55667788);  // 8-byte padding gap starting at byte 28
        BankBuilder hirc;
        hirc.u32(0);
        BankBuilder padded;
        padded.chunk("BKHD", bkhd).chunk("HIRC", hirc);

        const auto key30 = header_key(0x73, 30);  // cuts into the BKHD padding gap
        const auto enc30 = xored(padded.data(), key30);

        const auto plain_root = parse(padded);
        REQUIRE(plain_root->error_count() == 0);
        CHECK(write_bank(*plain_root, WriteOptions{.xorpad = key30}) == enc30);

        const auto root30 = parse_with_key(enc30, key30);
        REQUIRE(root30->error_count() == 0);
        CHECK(write_bank(*root30, WriteOptions{.xorpad = std::span<const std::uint8_t>{}}) == padded.data());
        CHECK(write_bank(*root30, WriteOptions{.xorpad = key}) == xored(padded.data(), key));
    }
    SECTION("editing a field on the key boundary keeps the edited value across rekeying") {
        const auto key18 = header_key(0x92, 18);  // cuts inside dwLanguageID (16..19)
        const auto enc18 = xored(plain.data(), key18);
        const auto root = parse_with_key(enc18, key18);
        REQUIRE(root->error_count() == 0);

        auto& header = const_cast<Object&>(object_of(child_object(*root, 0), "AkBankHeader"));
        auto& lang_field = const_cast<Field&>(field_of(header, "dwLanguageID"));
        constexpr std::int64_t kNewLang = 0x12345678;
        lang_field.set_value(kNewLang);

        const auto rewritten18 = write_bank(*root, WriteOptions{.xorpad = key18});
        const auto reparsed18 = parse_with_key(rewritten18, key18);
        CHECK(reparsed18->error_count() == 0);
        CHECK(reparsed18->lang() == kNewLang);

        const auto rewritten24 = write_bank(*root, WriteOptions{.xorpad = key});
        const auto reparsed24 = parse_with_key(rewritten24, key);
        CHECK(reparsed24->error_count() == 0);
        CHECK(reparsed24->lang() == kNewLang);
    }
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
