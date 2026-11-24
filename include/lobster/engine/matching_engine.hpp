#pragma once

/// \file matching_engine.hpp
/// Single-instrument, single-threaded, deterministic matching engine.
///
/// Determinism contract: given the same EngineConfig and the same sequence of
/// commands, the engine produces the same events (including sequence numbers)
/// and the same final book on every platform. There is no wall clock, no
/// randomness, no floating point and no dependency on hash-map iteration
/// order anywhere in the matching path.

#include <cstddef>
#include <cstdint>

#include "lobster/book/order_book.hpp"
#include "lobster/core/expected.hpp"
#include "lobster/engine/commands.hpp"
#include "lobster/engine/events.hpp"

namespace lobster {

enum class OrderStatus : std::uint8_t {
  kResting,          ///< No fills; the full quantity rests on the book.
  kPartiallyFilled,  ///< Some fills; the remainder rests on the book.
  kFilled,           ///< Completely filled.
  kCancelled,        ///< Remainder cancelled (IOC/market), possibly after fills.
};

[[nodiscard]] std::string_view to_string(OrderStatus status) noexcept;

/// Synchronous response to submit()/replace().
struct ExecutionReport {
  OrderId id{};
  OrderStatus status{};
  Quantity filled{};
  Quantity resting{};  ///< Quantity left on the book after this command.

  friend bool operator==(const ExecutionReport&, const ExecutionReport&) = default;
};

struct EngineStats {
  std::uint64_t commands{};
  std::uint64_t rejects{};
  std::uint64_t trades{};
  Quantity volume{};
  friend bool operator==(const EngineStats&, const EngineStats&) = default;
};

/// What to do when an aggressor would trade against a resting order from the
/// same account. Prevention is evaluated per resting order, in priority order.
enum class SelfTradePrevention : std::uint8_t {
  kNone,             ///< Allow self-trades.
  kCancelResting,    ///< Cancel the resting order and keep matching.
  kCancelAggressor,  ///< Cancel the aggressor's remainder; resting order untouched.
  kCancelBoth,       ///< Cancel the resting order and the aggressor's remainder.
};

[[nodiscard]] std::string_view to_string(SelfTradePrevention mode) noexcept;

struct EngineConfig {
  SelfTradePrevention self_trade_prevention{SelfTradePrevention::kNone};
  /// Capacity hint for the order index. 0 = grow on demand. Setting it to
  /// the expected peak number of resting orders removes rehash pauses from
  /// the latency tail at the cost of memory reserved up front.
  std::size_t expected_resting_orders{0};

  friend bool operator==(const EngineConfig&, const EngineConfig&) = default;
};

class MatchingEngine {
 public:
  /// `sink` is optional and non-owning; it must outlive the engine or be
  /// detached with set_sink(nullptr) first.
  /// May throw std::bad_alloc if `config.expected_resting_orders` is set.
  explicit MatchingEngine(EngineConfig config = {}, EventSink* sink = nullptr)
      : config_(config), sink_(sink) {
    if (config_.expected_resting_orders > 0) book_.reserve(config_.expected_resting_orders);
  }

  MatchingEngine(const MatchingEngine&) = delete;
  MatchingEngine& operator=(const MatchingEngine&) = delete;
  MatchingEngine(MatchingEngine&&) noexcept = default;
  MatchingEngine& operator=(MatchingEngine&&) noexcept = default;
  ~MatchingEngine() = default;

  void set_sink(EventSink* sink) noexcept { sink_ = sink; }

  /// Errors (all leave the engine unchanged and emit OrderRejected):
  ///   kInvalidQuantity, kInvalidPrice, kInvalidOrder, kDuplicateOrderId,
  ///   kWouldCross (post-only), kInsufficientLiquidity (FOK),
  ///   kNoLiquidity (market order against an empty side).
  Expected<ExecutionReport> submit(const NewOrder& order);

  /// Errors: kUnknownOrderId.
  Expected<void> cancel(const CancelOrder& cancel);

  /// See ReplaceOrder for priority rules.
  /// Errors: kUnknownOrderId, kInvalidPrice, kInvalidQuantity.
  Expected<ExecutionReport> replace(const ReplaceOrder& replace);

  /// Dispatches any Command; the uniform entry point used by journal replay.
  Expected<void> execute(const Command& command);

  [[nodiscard]] const OrderBook& book() const noexcept { return book_; }
  [[nodiscard]] const EngineConfig& config() const noexcept { return config_; }
  [[nodiscard]] const EngineStats& stats() const noexcept { return stats_; }
  [[nodiscard]] SequenceNumber last_sequence() const noexcept { return sequence_; }

 private:
  struct Aggressor {
    OrderId id{};
    AccountId account{};
    Side side{Side::kBuy};
    OrderType type{OrderType::kLimit};
    Price limit{};
    TimeInForce time_in_force{TimeInForce::kGoodTillCancel};
  };

  [[nodiscard]] Expected<void> validate(const NewOrder& order) const;
  /// Quantity `order` would actually execute right now, honouring
  /// self-trade prevention. Used for the side-effect-free FOK check.
  [[nodiscard]] Quantity fillable_quantity(const NewOrder& order, std::optional<Price> limit) const;
  /// Matches, then rests or cancels the remainder. Never fails.
  ExecutionReport execute_aggressor(const Aggressor& aggressor, Quantity quantity);
  Unexpected<Error> reject(OrderId id, Error error);
  void emit(const EventBody& body);

  EngineConfig config_;
  EventSink* sink_;
  OrderBook book_;
  SequenceNumber sequence_{};
  EngineStats stats_{};
};

}  // namespace lobster
