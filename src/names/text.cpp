#include "text.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace wwiser::detail {
namespace {

bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

bool is_continuation(unsigned char c) noexcept {
    return (c & 0xC0) == 0x80;
}

// Whether the 8 bytes at `data` are all ASCII.
bool ascii8(const char* data) noexcept {
    std::uint64_t word = 0;
    std::memcpy(&word, data, sizeof(word));
    return (word & 0x8080808080808080ULL) == 0;
}

// Strict enough to reject cp-1252 text, which almost never forms valid sequences.
// Reports are ASCII almost all through: such runs are checked 8 bytes at once.
bool is_valid_utf8(std::string_view text) noexcept {
    std::size_t i = 0;
    while (i < text.size()) {
        if (i + 8 <= text.size() && ascii8(text.data() + i)) {
            i += 8;
            continue;
        }
        const auto c = static_cast<unsigned char>(text[i]);
        std::size_t extra = 0;
        if (c < 0x80) {
            extra = 0;
        } else if (c >= 0xC2 && c <= 0xDF) {
            extra = 1;
        } else if (c >= 0xE0 && c <= 0xEF) {
            extra = 2;
        } else if (c >= 0xF0 && c <= 0xF4) {
            extra = 3;
        } else {
            return false;
        }
        if (i + extra >= text.size() && extra > 0) {
            return false;  // truncated sequence
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            if (!is_continuation(static_cast<unsigned char>(text[i + k]))) {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

std::string latin1_to_utf8(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x80) {
            result += ch;
        } else {
            result += static_cast<char>(0xC0 | (c >> 6));
            result += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return result;
}

// Decodes one code point; advances `i`. Invalid bytes are returned as is.
char32_t next_code_point(std::string_view text, std::size_t& i) noexcept {
    const auto c = static_cast<unsigned char>(text[i]);
    std::size_t extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (i + extra >= text.size()) {
        extra = 0;
    }
    char32_t value = extra == 0 ? c : c & (0x3F >> extra);
    for (std::size_t k = 1; k <= extra; ++k) {
        value = (value << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
    }
    i += extra + 1;
    return value;
}

// Four hex digits of \uXXXX at text[pos], or nothing.
std::optional<std::uint32_t> hex4(std::string_view text, std::size_t pos) {
    std::uint32_t value = 0;
    if (pos + 4 > text.size()) {
        return std::nullopt;
    }
    const auto [end, error] = std::from_chars(text.data() + pos, text.data() + pos + 4, value, 16);
    if (error != std::errc() || end != text.data() + pos + 4) {
        return std::nullopt;
    }
    return value;
}

}  // namespace

std::string ascii_lower(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](char c) { return ascii_lower(c); });
    return result;
}

bool iequals(std::string_view a, std::string_view b) noexcept {
    return std::ranges::equal(a, b, [](char x, char y) { return ascii_lower(x) == ascii_lower(y); });
}

std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

void append_utf8(std::string& out, std::uint32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

std::optional<std::string> read_text(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) {
        return std::nullopt;
    }
    // in one read: SoundbanksInfo of a big game is hundreds of MB
    std::string data(static_cast<std::size_t>(in.tellg()), '\0');
    in.seekg(0);
    if (!in.read(data.data(), static_cast<std::streamsize>(data.size()))) {
        return std::nullopt;
    }

    constexpr std::string_view kBom = "\xEF\xBB\xBF";
    if (std::string_view(data).starts_with(kBom)) {
        data.erase(0, kBom.size());
    }
    if (is_valid_utf8(data)) {
        return data;
    }
    return latin1_to_utf8(data);
}

// The text of a JSON string as written between its quotes; a broken escape
// stays as it is.
std::string json_unescape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\' || i + 1 >= text.size()) {
            out += text[i];
            continue;
        }
        const char kind = text[++i];
        switch (kind) {
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                auto code = hex4(text, i + 1);
                if (!code) {
                    out += "\\u";
                    break;
                }
                i += 4;
                // a surrogate pair: 😀
                const auto low = *code >= 0xD800 && *code < 0xDC00 && text.substr(i + 1, 2) == "\\u" ? hex4(text, i + 3)
                                                                                                     : std::nullopt;
                if (low && *low >= 0xDC00 && *low < 0xE000) {
                    code = 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00);
                    i += 6;
                }
                append_utf8(out, *code);
                break;
            }
            default: out += kind;  // \\ \" \/
        }
    }
    return out;
}

std::vector<std::string> split_utf8(std::string_view text, std::u32string_view separators) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t begin = i;
        const char32_t code_point = next_code_point(text, i);
        if (separators.find(code_point) != std::u32string_view::npos) {
            parts.emplace_back(text.substr(start, begin - start));
            start = i;
        }
    }
    parts.emplace_back(text.substr(start));
    return parts;
}

std::size_t utf8_length(std::string_view text) noexcept {
    return static_cast<std::size_t>(
        std::ranges::count_if(text, [](char c) { return !is_continuation(static_cast<unsigned char>(c)); }));
}

}  // namespace wwiser::detail
