#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Text helpers for name files. Names are kept as UTF-8. Internal.

namespace wwiser::detail {

constexpr char ascii_lower(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

constexpr char ascii_upper(char c) noexcept {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

std::string ascii_lower(std::string_view text);
bool iequals(std::string_view a, std::string_view b) noexcept;

// Python str.strip(): removes surrounding whitespace.
std::string_view trim(std::string_view text) noexcept;

// Appends a code point as UTF-8.
void append_utf8(std::string& out, std::uint32_t code);

// The whole text of a file. UTF-8 (with or without BOM) is tried first, then
// Latin-1 (cp-1252 files). nullopt if the file can't be opened.
std::optional<std::string> read_text(const std::filesystem::path& file);

// The lines of a text without their ends, as views into it: \n, \r\n and \r
// end a line (Python universal newlines), no empty line after the last end.
// A name file can be hundreds of megabytes, a copy of each line doubles that.
class Lines {
public:
    class iterator {
    public:
        using value_type = std::string_view;
        using difference_type = std::ptrdiff_t;

        iterator() = default;
        iterator(std::string_view text, std::size_t start) : text_(text), start_(start) { find_end(); }

        std::string_view operator*() const { return text_.substr(start_, end_ - start_); }
        iterator& operator++() {
            const bool crlf = end_ + 1 < text_.size() && text_[end_] == '\r' && text_[end_ + 1] == '\n';
            start_ = end_ + (crlf ? 2 : 1);
            find_end();
            return *this;
        }
        iterator operator++(int) {
            iterator before = *this;
            ++*this;
            return before;
        }
        bool operator==(const iterator& other) const noexcept { return start_ == other.start_; }

    private:
        void find_end() {
            if (start_ >= text_.size()) {
                start_ = end_ = text_.size();
                return;
            }
            end_ = std::min(text_.find_first_of("\r\n", start_), text_.size());
        }

        std::string_view text_;
        std::size_t start_ = 0;
        std::size_t end_ = 0;
    };

    explicit Lines(std::string_view text) : text_(text) {}
    iterator begin() const { return {text_, 0}; }
    iterator end() const { return {text_, text_.size()}; }

private:
    std::string_view text_;
};

// The text of a JSON string as written between its quotes, unescaped; a
// broken escape stays as it is.
std::string json_unescape(std::string_view text);

// Splits UTF-8 text at any of the separator code points; empty parts are kept.
std::vector<std::string> split_utf8(std::string_view text, std::u32string_view separators);

// Number of code points in UTF-8 text.
std::size_t utf8_length(std::string_view text) noexcept;

}  // namespace wwiser::detail
