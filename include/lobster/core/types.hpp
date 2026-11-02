#pragma once

/// \file types.hpp
/// Vocabulary types shared by every lobster module.
///
/// All identifiers and amounts are strong integer types: a Price cannot be
/// passed where a Quantity is expected, and nothing converts implicitly to or
/// from a raw integer. Prices are expressed in integer ticks; the engine never
/// touches floating point, which is what makes replay bit-for-bit
/// deterministic across platforms.

#include <compare>
#include <concepts>
#include <cstdint>
#include <functional>
#include <limits>
#include <string_view>

namespace lobster {

/// A tagged integer. `Arithmetic` enables +, - and scalar comparison helpers
/// for amounts (quantities); identifiers stay opaque.
template <typename Tag, std::integral Rep, bool Arithmetic = false>
class StrongInt {
 public:
  using rep_type = Rep;

  constexpr StrongInt() noexcept = default;
  constexpr explicit StrongInt(Rep value) noexcept : value_(value) {}

  [[nodiscard]] constexpr Rep value() const noexcept { return value_; }

  friend constexpr bool operator==(StrongInt, StrongInt) noexcept = default;
  friend constexpr auto operator<=>(StrongInt, StrongInt) noexcept = default;

  // Arithmetic is unchecked by design; callers validate ranges at the API
  // boundary (see kMaxQuantity) so that internal sums cannot overflow.
  friend constexpr StrongInt operator+(StrongInt a, StrongInt b) noexcept
    requires Arithmetic
  {
    return StrongInt{static_cast<Rep>(a.value_ + b.value_)};
  }
  friend constexpr StrongInt operator-(StrongInt a, StrongInt b) noexcept
    requires Arithmetic
  {
    return StrongInt{static_cast<Rep>(a.value_ - b.value_)};
  }
  constexpr StrongInt& operator+=(StrongInt other) noexcept
    requires Arithmetic
  {
    value_ = static_cast<Rep>(value_ + other.value_);
    return *this;
  }
  constexpr StrongInt& operator-=(StrongInt other) noexcept
    requires Arithmetic
  {
    value_ = static_cast<Rep>(value_ - other.value_);
    return *this;
  }

 private:
  Rep value_{};
};

// clang-format off
struct OrderIdTag {};
struct AccountIdTag {};
struct PriceTag {};
struct QuantityTag {};
struct SequenceTag {};
// clang-format on

using OrderId = StrongInt<OrderIdTag, std::uint64_t>;
using AccountId = StrongInt<AccountIdTag, std::uint32_t>;
/// Price in integer ticks. Signed so that spreads and differences are
/// representable, but only strictly positive prices are accepted as input.
using Price = StrongInt<PriceTag, std::int64_t>;
using Quantity = StrongInt<QuantityTag, std::int64_t, /*Arithmetic=*/true>;
/// Monotonic engine sequence number; the sole notion of time in the engine.
using SequenceNumber = StrongInt<SequenceTag, std::uint64_t>;

/// Upper bounds accepted at the API boundary. They are chosen so that
/// price * quantity, and the sum of all resting quantity at a level, fit in a
/// signed 64-bit integer with ample headroom.
inline constexpr Price kMaxPrice{1'000'000'000};        // 1e9 ticks
inline constexpr Quantity kMaxQuantity{1'000'000'000};  // 1e9 units
inline constexpr Price kMinPrice{1};
inline constexpr Quantity kZeroQuantity{0};

enum class Side : std::uint8_t { kBuy, kSell };

enum class OrderType : std::uint8_t {
  kLimit,
  kMarket,  ///< Executes against available liquidity; never rests.
};

enum class TimeInForce : std::uint8_t {
  kGoodTillCancel,     ///< Remainder rests on the book.
  kImmediateOrCancel,  ///< Remainder is cancelled after matching.
  kFillOrKill,         ///< Either fills completely and immediately, or not at all.
};

[[nodiscard]] constexpr Side opposite(Side side) noexcept {
  return side == Side::kBuy ? Side::kSell : Side::kBuy;
}

/// True if an order on `side` with limit `limit` may trade at `resting`.
[[nodiscard]] constexpr bool crosses(Side side, Price limit, Price resting) noexcept {
  return side == Side::kBuy ? limit >= resting : limit <= resting;
}

[[nodiscard]] constexpr std::string_view to_string(Side side) noexcept {
  return side == Side::kBuy ? "BUY" : "SELL";
}

[[nodiscard]] constexpr std::string_view to_string(OrderType type) noexcept {
  return type == OrderType::kLimit ? "LIMIT" : "MARKET";
}

[[nodiscard]] constexpr std::string_view to_string(TimeInForce tif) noexcept {
  switch (tif) {
    case TimeInForce::kGoodTillCancel:
      return "GTC";
    case TimeInForce::kImmediateOrCancel:
      return "IOC";
    case TimeInForce::kFillOrKill:
      return "FOK";
  }
  return "?";
}

[[nodiscard]] constexpr bool is_valid_price(Price price) noexcept {
  return price >= kMinPrice && price <= kMaxPrice;
}

[[nodiscard]] constexpr bool is_valid_quantity(Quantity qty) noexcept {
  return qty > kZeroQuantity && qty <= kMaxQuantity;
}

}  // namespace lobster

// Specialising std::hash for a program-defined type is explicitly permitted
// by [namespace.std]; cert-dcl58-cpp cannot tell the difference.
// NOLINTBEGIN(cert-dcl58-cpp)
template <typename Tag, typename Rep, bool Arithmetic>
struct std::hash<lobster::StrongInt<Tag, Rep, Arithmetic>> {
  [[nodiscard]] std::size_t operator()(lobster::StrongInt<Tag, Rep, Arithmetic> v) const noexcept {
    return std::hash<Rep>{}(v.value());
  }
};
// NOLINTEND(cert-dcl58-cpp)
