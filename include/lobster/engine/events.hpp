#pragma once

/// \file events.hpp
/// Outbound event stream. Every state change the engine makes is reported as
/// exactly one Event with a strictly increasing sequence number, so a
/// consumer can rebuild the book (or audit it) from events alone.

#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <variant>
#include <vector>

#include "lobster/core/error.hpp"
#include "lobster/core/types.hpp"

namespace lobster {

enum class CancelReason : std::uint8_t {
  kUserRequested,      ///< Explicit CancelOrder.
  kUnfilledImmediate,  ///< IOC / market remainder that could not trade.
  kSelfTrade,          ///< Removed by self-trade prevention.
};

[[nodiscard]] std::string_view to_string(CancelReason reason) noexcept;

struct OrderAccepted {
  OrderId id{};
  Side side{};
  Price price{};
  Quantity quantity{};
  friend bool operator==(const OrderAccepted&, const OrderAccepted&) = default;
};

struct OrderRejected {
  OrderId id{};
  ErrorCode reason{};
  friend bool operator==(const OrderRejected&, const OrderRejected&) = default;
};

struct Trade {
  OrderId aggressor{};
  OrderId resting{};
  Side aggressor_side{};
  Price price{};  ///< Always the resting order's price.
  Quantity quantity{};
  friend bool operator==(const Trade&, const Trade&) = default;
};

/// The (remaining part of an) order was added to the book.
struct OrderRested {
  OrderId id{};
  Side side{};
  Price price{};
  Quantity quantity{};
  friend bool operator==(const OrderRested&, const OrderRested&) = default;
};

struct OrderCancelled {
  OrderId id{};
  Quantity quantity{};  ///< Open quantity that was cancelled.
  CancelReason reason{};
  friend bool operator==(const OrderCancelled&, const OrderCancelled&) = default;
};

struct OrderReplaced {
  OrderId id{};
  Price price{};
  Quantity quantity{};
  bool priority_retained{};
  friend bool operator==(const OrderReplaced&, const OrderReplaced&) = default;
};

using EventBody =
    std::variant<OrderAccepted, OrderRejected, Trade, OrderRested, OrderCancelled, OrderReplaced>;

struct Event {
  SequenceNumber sequence{};
  EventBody body;
  friend bool operator==(const Event&, const Event&) = default;
};

/// Receives events synchronously, in sequence order, on the calling thread.
class EventSink {
 public:
  EventSink() = default;
  virtual ~EventSink() = default;
  EventSink(const EventSink&) = delete;
  EventSink& operator=(const EventSink&) = delete;
  EventSink(EventSink&&) = delete;
  EventSink& operator=(EventSink&&) = delete;

  virtual void on_event(const Event& event) = 0;
};

/// Sink that keeps every event; useful for tests and tooling.
class RecordingSink final : public EventSink {
 public:
  void on_event(const Event& event) override { events_.push_back(event); }

  [[nodiscard]] const std::vector<Event>& events() const noexcept { return events_; }
  void clear() noexcept { events_.clear(); }

  /// The most recent event body of type T, if any.
  template <typename T>
  [[nodiscard]] std::optional<T> last() const {
    for (const Event& event : events_ | std::views::reverse) {
      if (const T* body = std::get_if<T>(&event.body)) return *body;
    }
    return std::nullopt;
  }

  /// All event bodies of type T, in order.
  template <typename T>
  [[nodiscard]] std::vector<T> of_type() const {
    std::vector<T> out;
    for (const Event& e : events_) {
      if (const T* body = std::get_if<T>(&e.body)) out.push_back(*body);
    }
    return out;
  }

 private:
  std::vector<Event> events_;
};

}  // namespace lobster
