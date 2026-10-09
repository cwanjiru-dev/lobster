#pragma once

/// \file price_level.hpp
/// A FIFO queue of resting orders sharing one price.

#include <cstddef>
#include <list>

#include "lobster/core/types.hpp"

namespace lobster {

/// An order resting on the book. Plain value type; the book owns it.
struct RestingOrder {
  OrderId id{};
  AccountId account{};
  Side side{Side::kBuy};
  Price price{};
  Quantity remaining{};
  /// Time-priority stamp. Lower is older. Assigned by the engine.
  SequenceNumber priority{};

  friend bool operator==(const RestingOrder&, const RestingOrder&) = default;
};

/// Orders at a single price in strict arrival (time-priority) order.
///
/// std::list is used for its iterator stability: the book's id index stores
/// iterators into these queues, so a cancel anywhere in the queue is O(1)
/// once the order is located. See README "Design trade-offs".
class PriceLevel {
 public:
  using Queue = std::list<RestingOrder>;
  using iterator = Queue::iterator;
  using const_iterator = Queue::const_iterator;

  explicit PriceLevel(Price price) noexcept : price_(price) {}

  [[nodiscard]] Price price() const noexcept { return price_; }
  [[nodiscard]] Quantity total_quantity() const noexcept { return total_; }
  [[nodiscard]] std::size_t order_count() const noexcept { return orders_.size(); }
  [[nodiscard]] bool empty() const noexcept { return orders_.empty(); }

  [[nodiscard]] RestingOrder& front() noexcept;
  [[nodiscard]] const RestingOrder& front() const noexcept;
  [[nodiscard]] const Queue& orders() const noexcept { return orders_; }

  /// Appends at the back of the queue (lowest priority).
  iterator push_back(const RestingOrder& order);

  /// Decreases an order's remaining quantity by `delta` (0 < delta <= remaining).
  void reduce(iterator it, Quantity delta) noexcept;

  /// Removes an order from the queue.
  void erase(iterator it) noexcept;

 private:
  Price price_;
  Quantity total_{};
  Queue orders_;
};

}  // namespace lobster
