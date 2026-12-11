// libFuzzer target: the matching engine driven by arbitrary journals.
//
// The input is split into lines and replayed through a fresh engine (with
// self-trade prevention chosen by the first byte, so every mode is reached).
// After every command the book must pass OrderBook::validate(): totals in
// sync, index consistent, no empty levels, never crossed. Rejections and
// parse errors are expected and ignored; crashes, sanitizer reports and
// invariant violations are findings.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "lobster/engine/matching_engine.hpp"
#include "lobster/journal/codec.hpp"

namespace {

constexpr std::array kModes = {
    lobster::SelfTradePrevention::kNone,
    lobster::SelfTradePrevention::kCancelResting,
    lobster::SelfTradePrevention::kCancelAggressor,
    lobster::SelfTradePrevention::kCancelBoth,
};

}  // namespace

// The entry point's name and signature are fixed by libFuzzer.
// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  if (size == 0) return 0;
  // libFuzzer hands over raw bytes; viewing them as chars is the intent.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const std::string_view input{reinterpret_cast<const char*>(data), size};
  const auto mode = kModes[static_cast<unsigned char>(input.front()) % kModes.size()];
  lobster::MatchingEngine engine{lobster::EngineConfig{mode}};

  std::string_view rest = input.substr(1);
  while (!rest.empty()) {
    const std::size_t eol = rest.find('\n');
    const std::string_view line = rest.substr(0, eol);
    rest = eol == std::string_view::npos ? std::string_view{} : rest.substr(eol + 1);

    const auto parsed = lobster::journal::parse_command(line);
    if (!parsed) continue;
    const std::optional<lobster::Command>& command = *parsed;
    if (!command) continue;
    (void)engine.execute(*command);
    if (!engine.book().validate()) __builtin_trap();
  }
  return 0;
}
