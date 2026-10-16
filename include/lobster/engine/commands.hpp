#pragma once

/// \file commands.hpp
/// Inbound instructions to the matching engine.

#include <variant>

#include "lobster/core/types.hpp"

namespace lobster {

struct NewOrder {
  OrderId id{};
  AccountId account{};
  Side side{Side::kBuy};
  OrderType type{OrderType::kLimit};
  /// Limit price in ticks. Ignored (and normalised to 0 in journals) for
  /// market orders.
  Price price{};
  Quantity quantity{};
  TimeInForce time_in_force{TimeInForce::kGoodTillCancel};
  /// Reject instead of trading if the order would take liquidity on arrival.
  bool post_only{false};

  friend bool operator==(const NewOrder&, const NewOrder&) = default;
};

struct CancelOrder {
  OrderId id{};

  friend bool operator==(const CancelOrder&, const CancelOrder&) = default;
};

/// Cancel/replace. `quantity` is the new *open* quantity.
///
/// Priority rules (in line with most price-time venues):
///   * same price, quantity decreased or unchanged -> keeps time priority
///   * price changed or quantity increased          -> loses priority; the
///     order is re-entered as a new aggressive limit order and may trade.
struct ReplaceOrder {
  OrderId id{};
  Price price{};
  Quantity quantity{};

  friend bool operator==(const ReplaceOrder&, const ReplaceOrder&) = default;
};

using Command = std::variant<NewOrder, CancelOrder, ReplaceOrder>;

}  // namespace lobster
