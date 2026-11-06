#pragma once

#include <cstdint>
#include <functional>
#include <string_view>

namespace wwiser {

enum class LogLevel : std::uint8_t { Debug, Info, Warning, Error };

// Receives progress and problems; the library never prints by itself.
using Logger = std::function<void(LogLevel, std::string_view)>;

}  // namespace wwiser
