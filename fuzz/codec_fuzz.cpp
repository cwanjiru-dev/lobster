// libFuzzer target: the journal codec.
//
// Properties checked for every input line:
//   * parse_command() never crashes, hangs or trips a sanitizer;
//   * every successfully parsed command survives format -> parse unchanged.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "lobster/journal/codec.hpp"

// The entry point's name and signature are fixed by libFuzzer.
// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  // libFuzzer hands over raw bytes; viewing them as chars is the intent.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const std::string_view line{reinterpret_cast<const char*>(data), size};

  const auto parsed = lobster::journal::parse_command(line);
  if (!parsed) return 0;
  const std::optional<lobster::Command>& command = *parsed;
  if (!command) return 0;

  const std::string text = lobster::journal::format_command(*command);
  const auto reparsed = lobster::journal::parse_command(text);
  if (!reparsed) __builtin_trap();  // formatted output must always parse
  const std::optional<lobster::Command>& again = *reparsed;
  if (!again || !(*again == *command)) __builtin_trap();  // round trip must be exact
  return 0;
}
