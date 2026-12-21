#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace wwiser;

TEST_CASE("reads numbers in both endiannesses") {
    Reader reader({0x01, 0x02, 0x03, 0x04, 0x01, 0x02, 0x03, 0x04});
    CHECK(reader.u32() == 0x04030201u);
    reader.set_big_endian(true);
    CHECK(reader.u32() == 0x01020304u);
    CHECK(reader.eof());
}

TEST_CASE("guesses endianness from a size field") {
    Reader little({0, 0, 0, 0, 0x14, 0, 0, 0});
    little.guess_endian32(4);
    CHECK_FALSE(little.big_endian());

    Reader big({0, 0, 0, 0, 0, 0, 0, 0x14});
    big.guess_endian32(4);
    CHECK(big.big_endian());
    CHECK(big.position() == 0);
}

TEST_CASE("xorpad applies to numeric reads only") {
    Reader reader({0xFF, 0x00, 0x00, 0x00, 'A', 'B', 'C', 'D'});
    reader.set_xorpad({0xFF, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF});
    CHECK(reader.u32() == 0u);
    CHECK(reader.fourcc() == FourCC::from("ABCD"));
}

TEST_CASE("strings drop one trailing null") {
    Reader reader({'i', 'Z', 0, 'x'});
    CHECK(reader.str(3) == "iZ");
    CHECK(reader.str(0).empty());
}

TEST_CASE("reading past the end throws") {
    Reader reader({0x01, 0x02});
    CHECK_THROWS_AS(reader.u32(), ReaderError);
    CHECK_THROWS_AS(reader.gap(3), ReaderError);
    CHECK_THROWS_AS(reader.skip(-1), ReaderError);
}

TEST_CASE("Reader same_bytes checks disk metadata and survives concurrent load_from_disk") {
    const auto file = std::filesystem::temp_directory_path() / "wwiser_reader_same_bytes.bin";
    const std::vector<std::uint8_t> content{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(content.data()), static_cast<std::streamsize>(content.size()));
    }
    const auto mtime = std::filesystem::last_write_time(file);
    DiskBytes disk{4, 4, file, 4, content.size(), mtime};
    DiskBytes diff_size = disk;
    diff_size.file_size = content.size() + 1;

    Reader a({1, 2, 3, 4, 9, 10, 11, 12}, disk);
    Reader b({1, 2, 3, 4, 9, 10, 11, 12}, disk);
    CHECK(a.same_bytes(b));

    Reader c({1, 2, 3, 4, 9, 10, 11, 12}, diff_size);
    CHECK_THROWS_AS(a.same_bytes(c), ReaderError);

    std::atomic<bool> done{false};
    std::atomic<bool> failed{false};
    std::jthread reader_thread([&] {
        while (!done.load(std::memory_order_relaxed)) {
            if (!a.same_bytes(b)) {
                failed.store(true, std::memory_order_relaxed);
            }
        }
    });
    a.load_from_disk();
    done.store(true, std::memory_order_relaxed);
    reader_thread.join();
    CHECK_FALSE(failed.load());
    CHECK(a.same_bytes(b));
    CHECK_FALSE(a.disk().has_value());

    std::filesystem::remove(file);
}
