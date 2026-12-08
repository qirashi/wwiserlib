#include "tree_helpers.h"

#include <sstream>

using namespace wwiser;

TEST_CASE("parses header, media index and data") {
    BankBuilder media_index;
    media_index.u32(290016793).u32(0).u32(16);
    BankBuilder data;
    data.zeros(16);

    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(456382354)).chunk("DIDX", media_index).chunk("DATA", data);

    const auto root = parse(bank);
    REQUIRE(root->version() == 135);
    CHECK(root->id() == 456382354);
    CHECK(root->lang() == 393239870);
    CHECK(root->error_count() == 0);
    CHECK(root->skip_count() == 0);
    REQUIRE(root->children().size() == 3);

    const Object& header = child_object(*root, 0);
    CHECK(header.name() == "BankHeader");
    const Object& bank_header = child_object(header, 2);
    CHECK(field_of(bank_header, "dwSoundBankID").int_value() == 456382354);
    CHECK(field_of(bank_header, "uAltValues").parts().size() == 2);

    const Object& index = child_object(*root, 1);
    CHECK(index.name() == "MediaIndex");
    REQUIRE(index.children().size() > 2);
    const Node& entries = *index.children()[2];
    REQUIRE(entries.children().size() == 1);
    const Object& entry = child_object(entries, 0);
    CHECK(field_of(entry, "id").int_value() == 290016793);
    CHECK(field_of(entry, "uSize").int_value() == 16);

    CHECK(child_object(*root, 2).name() == "DataChunk");
}

TEST_CASE("bank type and hash start at bank version 143") {
    SECTION("v142 uses the original header") {
        BankBuilder header;
        header.u32(142).u32(1).u32(0).u32(16).u32(0).zeros(4);
        BankBuilder bank;
        bank.chunk("BKHD", header);

        const auto root = parse(bank);
        CHECK(root->error_count() == 0);
        const auto& fields = object_of(child_object(*root, 0), "AkBankHeader");
        CHECK(field_of(fields, "padding").size() == 4);
    }

    SECTION("v143 reads the type and hash") {
        BankBuilder header;
        header.u32(143).u32(1).u32(0).u32(16).u32(0).u32(30).zeros(16).zeros(4);
        BankBuilder bank;
        bank.chunk("BKHD", header);

        const auto root = parse(bank);
        CHECK(root->error_count() == 0);
        const auto& fields = object_of(child_object(*root, 0), "AkBankHeader");
        CHECK(field_of(fields, "dwSoundBankType").int_value() == 30);
        CHECK(field_of(fields, "abyBankHash").size() == 16);
        CHECK(field_of(fields, "padding").size() == 4);
    }
}

TEST_CASE("parses all string mapping groups") {
    BankBuilder mappings;
    mappings.u32(1).u32(1).u32(100).u8(5).tag("first");
    mappings.u32(1).u32(1).u32(200).u8(6).tag("second");
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("STID", mappings);

    const auto root = parse(bank);
    CHECK(root->error_count() == 0);
    CHECK(root->skip_count() == 0);
    CHECK(root->strings() == std::vector<std::string>{"first", "second"});
}

TEST_CASE("accepts an empty string mapping chunk") {
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("STID", BankBuilder{});

    const auto root = parse(bank);
    CHECK(root->error_count() == 0);
    CHECK(root->strings().empty());
}

TEST_CASE("rejects files that are not banks") {
    BankBuilder not_bank;
    not_bank.tag("RIFF").u32(4).u32(0);
    CHECK_THROWS_AS(parse(not_bank), VersionError);

    BankBuilder unknown_chunk;
    unknown_chunk.chunk("BKHD", bank_header_v135(1)).chunk("ZZZZ", BankBuilder{});
    CHECK_THROWS_AS(parse(unknown_chunk), VersionError);
}

TEST_CASE("rejects truncated banks") {
    BankBuilder bank;
    bank.tag("BKHD").u32(20).u32(135);
    CHECK_THROWS_AS(parse(bank), ReaderError);
}

TEST_CASE("xml dump matches wwiser format") {
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(456382354));
    const auto root = parse(bank);

    std::ostringstream out;
    const Root* banks[] = {root.get()};
    write_xml(banks, out);
    const std::string xml = out.str();

    CHECK(xml.starts_with("<root filename=\"test.bnk\" path=\"\" version=\"135\">\n\t<object name=\"BankHeader\">\n"));
    CHECK(xml.find("\t\t<field type=\"4cc\" name=\"dwTag\" value=\"b&apos;BKHD&apos;\" "
                   "valuefmt=\"b&apos;BKHD&apos; [Bank Header]\"/>\n") != std::string::npos);
    CHECK(xml.find("<field type=\"bit16\" name=\"bDeviceAllocated\" value=\"0\" valuefmt=\"0\"/>") !=
          std::string::npos);
}
