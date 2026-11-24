#pragma once

/// \file order_book.hpp
/// Price-time priority limit order book (passive state only).
///
/// OrderBook stores resting orders and answers queries about them; it does
/// not decide *whether* orders trade. Matching policy lives in the engine
/// module, which drives the book through the narrow mutation API below.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "lobster/book/price_level.hpp"
#include "lobster/core/expected.hpp"
#include "lobster/core/types.hpp"

namespace lobster {

/// Aggregated view of one price level, as published in L2 market data.
struct LevelSummary {
  Price price{};
  Quantity quantity{};
  std::size_t order_count{};

  friend bool operator==(const LevelSummary&, const LevelSummary&) = default;
};

/// Per-order verdict used by OrderBook::executable_quantity_if().
enum class LiquidityDecision : std::uint8_t {
  kCount,  ///< The order would trade; count its quantity.
  kSkip,   ///< The order would be removed without trading; keep walking.
  kStop,   ///< Matching would stop at this order; count nothing further.
};

class OrderBook {
 public:
  OrderBook() = default;
  ~OrderBook() = default;

  // The id index holds iterators into the level queues, so a member-wise copy
  // would alias the source book. Moves are safe: std::map, std::list and
  // std::unordered_map all keep their nodes (and thus our iterators) on move.
  OrderBook(const OrderBook&) = delete;
  OrderBook& operator=(const OrderBook&) = delete;
  OrderBook(OrderBook&&) noexcept = default;
  OrderBook& operator=(OrderBook&&) noexcept = default;

  // ---------------------------------------------------------------- mutation

  /// Pre-sizes the id index for `orders` resting orders, so the index never
  /// rehashes (an O(n) pause) while the book stays below that size.
  void reserve(std::size_t orders) { index_.reserve(orders); }

  /// Adds an order at the back of its price level.
  /// Errors: kDuplicateOrderId, kInvalidPrice, kInvalidQuantity.
  Expected<void> add(const RestingOrder& order);

  /// Removes an order and returns its final state. Error: kUnknownOrderId.
  Expected<RestingOrder> remove(OrderId id);

  /// Lowers an order's remaining quantity *without* losing time priority.
  /// `new_remaining` must satisfy 0 < new_remaining <= current remaining.
  /// Errors: kUnknownOrderId, kInvalidQuantity.
  Expected<void> reduce_to(OrderId id, Quantity new_remaining);

  /// Executes `qty` against the highest-priority order on `side` and returns
  /// that order's state after the fill (remaining == 0 means it was removed).
  ///
  /// Preconditions (asserted): `side` is non-empty and
  /// 0 < qty <= best order's remaining quantity.
  RestingOrder fill_best(Side side, Quantity qty) noexcept;

  // ------------------------------------------------------------------ query

  [[nodiscard]] const RestingOrder* find(OrderId id) const noexcept;
  [[nodiscard]] bool contains(OrderId id) const noexcept { return index_.contains(id); }

  /// Highest-priority order on `side`, or nullptr if the side is empty.
  [[nodiscard]] const RestingOrder* best(Side side) const noexcept;
  [[nodiscard]] std::optional<Price> best_price(Side side) const noexcept;

  /// Quantity an aggressor on `aggressor_side` could execute right now,
  /// crossing at most to `limit` (nullopt = any price), counting no further
  /// than `cap`. Used for fill-or-kill pre-checks.
  [[nodiscard]] Quantity executable_quantity(Side aggressor_side, std::optional<Price> limit,
                                             Quantity cap) const noexcept;

  /// As executable_quantity(), but asks `decide(const RestingOrder&)` about
  /// every crossing order in priority order. O(orders) rather than
  /// O(levels); use only when per-order rules (e.g. self-trade prevention)
  /// change what would actually execute.
  template <typename F>
  [[nodiscard]] Quantity executable_quantity_if(Side aggressor_side, std::optional<Price> limit,
                                                Quantity cap, F decide) const {
    return visit_side(opposite(aggressor_side), [&](const auto& levels) {
      Quantity available{};
      for (const auto& [price, level] : levels) {
        if (limit && !crosses(aggressor_side, *limit, price)) break;
        for (const RestingOrder& order : level.orders()) {
          switch (decide(order)) {
            case LiquidityDecision::kCount:
              available += order.remaining;
              if (available >= cap) return cap;
              break;
            case LiquidityDecision::kSkip:
              break;
            case LiquidityDecision::kStop:
              return available;
          }
        }
      }
      return available;
    });
  }

  /// Top `max_levels` aggregated levels on `side`, best first.
  [[nodiscard]] std::vector<LevelSummary> depth(Side side, std::size_t max_levels) const;

  /// Visits every resting order on `side` in priority order (best level
  /// first, then FIFO within a level).
  template <typename F>
  void for_each_order(Side side, F visit) const {
    visit_side(side, [&](const auto& levels) {
      for (const auto& [price, level] : levels) {
        for (const RestingOrder& order : level.orders()) visit(order);
      }
    });
  }

  [[nodiscard]] std::size_t order_count() const noexcept { return index_.size(); }
  [[nodiscard]] std::size_t level_count(Side side) const noexcept;
  [[nodiscard]] bool empty() const noexcept { return index_.empty(); }

  /// Order-sensitive 64-bit FNV-1a digest of the full book state (levels,
  /// queue order, ids, accounts, remaining quantities). Two books with equal
  /// hashes are, for practical purposes, identical; used to verify that
  /// journal replay is deterministic.
  [[nodiscard]] std::uint64_t state_hash() const noexcept;

  /// Exhaustive internal consistency check (O(n)). Intended for tests, fuzzing
  /// and debug tooling. Error: kInvariantViolation with a description.
  [[nodiscard]] Expected<void> validate() const;

 private:
  using BidLevels = std::map<Price, PriceLevel, std::greater<>>;
  using AskLevels = std::map<Price, PriceLevel, std::less<>>;

  struct Locator {
    PriceLevel* level;  // stable: std::map nodes never move
    PriceLevel::iterator position;
  };

  template <typename F>
  decltype(auto) visit_side(Side side, F&& f) {
    return side == Side::kBuy ? std::forward<F>(f)(bids_) : std::forward<F>(f)(asks_);
  }
  template <typename F>
  decltype(auto) visit_side(Side side, F&& f) const {
    return side == Side::kBuy ? std::forward<F>(f)(bids_) : std::forward<F>(f)(asks_);
  }

  void erase_level_if_empty(const PriceLevel& level);

  BidLevels bids_;
  AskLevels asks_;
  std::unordered_map<OrderId, Locator> index_;
};

}  // namespace lobster
