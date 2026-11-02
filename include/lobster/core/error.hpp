#pragma once

/// \file error.hpp
/// Typed error codes. Every fallible lobster API returns
/// `Expected<T>` (see expected.hpp) carrying an `Error`; exceptions are
/// reserved for programmer errors such as calling `value()` on an error.

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace lobster {

enum class ErrorCode : std::uint8_t {
  // Order validation
  kInvalidPrice,
  kInvalidQuantity,
  kInvalidOrder,  ///< Structurally invalid combination (e.g. post-only market).
  kDuplicateOrderId,
  kUnknownOrderId,
  // Business rejections
  kWouldCross,             ///< Post-only order would have taken liquidity.
  kInsufficientLiquidity,  ///< Fill-or-kill could not be fully satisfied.
  kNoLiquidity,            ///< Market order arrived at an empty opposite side.
  // I/O and decoding
  kParseError,
  kIoError,
  // Internal consistency (only reported by OrderBook::validate()).
  kInvariantViolation,
};

[[nodiscard]] std::string_view to_string(ErrorCode code) noexcept;

/// An error code plus optional human-readable context. Cheap to construct for
/// the common case (empty message); context is only allocated when useful.
struct Error {
  ErrorCode code{};
  std::string message{};

  Error() = default;
  explicit Error(ErrorCode c) : code(c) {}
  Error(ErrorCode c, std::string msg) : code(c), message(std::move(msg)) {}

  [[nodiscard]] std::string describe() const;

  friend bool operator==(const Error& a, const Error& b) noexcept {
    return a.code == b.code;  // message is diagnostic only
  }
};

}  // namespace lobster
