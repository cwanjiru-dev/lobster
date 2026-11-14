#include "lobster/engine/matching_engine.hpp"

#include <algorithm>
#include <string>

#include "lobster/core/assert.hpp"

namespace lobster {

std::string_view to_string(CancelReason reason) noexcept {
  switch (reason) {
    case CancelReason::kUserRequested:
      return "USER";
    case CancelReason::kUnfilledImmediate:
      return "UNFILLED";
    case CancelReason::kSelfTrade:
      return "SELF_TRADE";
  }
  return "?";
}

std::string_view to_string(SelfTradePrevention mode) noexcept {
  switch (mode) {
    case SelfTradePrevention::kNone:
      return "none";
    case SelfTradePrevention::kCancelResting:
      return "cancel-resting";
    case SelfTradePrevention::kCancelAggressor:
      return "cancel-aggressor";
    case SelfTradePrevention::kCancelBoth:
      return "cancel-both";
  }
  return "?";
}

std::string_view to_string(OrderStatus status) noexcept {
  switch (status) {
    case OrderStatus::kResting:
      return "RESTING";
    case OrderStatus::kPartiallyFilled:
      return "PARTIALLY_FILLED";
    case OrderStatus::kFilled:
      return "FILLED";
    case OrderStatus::kCancelled:
      return "CANCELLED";
  }
  return "?";
}

Expected<ExecutionReport> MatchingEngine::submit(const NewOrder& order) {
  ++stats_.commands;
  if (auto valid = validate(order); !valid) return reject(order.id, std::move(valid).error());

  const bool is_market = order.type == OrderType::kMarket;
  const Price limit = is_market ? Price{} : order.price;
  const std::optional<Price> crossing_limit =
      is_market ? std::nullopt : std::optional<Price>{order.price};

  // Pre-trade checks that must not mutate state.
  if (order.post_only) {
    const auto best_opposite = book_.best_price(opposite(order.side));
    if (best_opposite && crosses(order.side, order.price, *best_opposite)) {
      return reject(order.id, Error{ErrorCode::kWouldCross});
    }
  }
  if (is_market && !book_.best(opposite(order.side))) {
    return reject(order.id, Error{ErrorCode::kNoLiquidity});
  }
  if (order.time_in_force == TimeInForce::kFillOrKill &&
      fillable_quantity(order, crossing_limit) < order.quantity) {
    return reject(order.id, Error{ErrorCode::kInsufficientLiquidity});
  }

  emit(OrderAccepted{order.id, order.side, limit, order.quantity});
  return execute_aggressor(
      Aggressor{order.id, order.account, order.side, order.type, limit, order.time_in_force},
      order.quantity);
}

Expected<void> MatchingEngine::cancel(const CancelOrder& cancel) {
  ++stats_.commands;
  auto removed = book_.remove(cancel.id);
  if (!removed) return reject(cancel.id, std::move(removed).error());
  emit(OrderCancelled{cancel.id, removed->remaining, CancelReason::kUserRequested});
  return {};
}

Expected<ExecutionReport> MatchingEngine::replace(const ReplaceOrder& replace) {
  ++stats_.commands;
  const RestingOrder* existing = book_.find(replace.id);
  if (existing == nullptr) {
    return reject(replace.id,
                  Error{ErrorCode::kUnknownOrderId, std::to_string(replace.id.value())});
  }
  if (!is_valid_price(replace.price)) return reject(replace.id, Error{ErrorCode::kInvalidPrice});
  if (!is_valid_quantity(replace.quantity)) {
    return reject(replace.id, Error{ErrorCode::kInvalidQuantity});
  }

  // In-place reduction keeps time priority.
  if (replace.price == existing->price && replace.quantity <= existing->remaining) {
    const auto reduced = book_.reduce_to(replace.id, replace.quantity);
    LOBSTER_ASSERT(reduced.has_value(), "validated reduce_to failed");
    emit(OrderReplaced{replace.id, replace.price, replace.quantity, /*priority_retained=*/true});
    return ExecutionReport{replace.id, OrderStatus::kResting, kZeroQuantity, replace.quantity};
  }

  // Otherwise: pull the order and re-enter it as a fresh aggressive GTC limit.
  auto removed = book_.remove(replace.id);
  LOBSTER_ASSERT(removed.has_value(), "order vanished during replace");
  emit(OrderReplaced{replace.id, replace.price, replace.quantity, /*priority_retained=*/false});
  return execute_aggressor(
      Aggressor{removed->id, removed->account, removed->side, OrderType::kLimit, replace.price,
                TimeInForce::kGoodTillCancel},
      replace.quantity);
}

Expected<void> MatchingEngine::execute(const Command& command) {
  return std::visit(
      [this](const auto& cmd) -> Expected<void> {
        using T = std::decay_t<decltype(cmd)>;
        if constexpr (std::is_same_v<T, NewOrder>) {
          return submit(cmd).transform([](const ExecutionReport&) {});
        } else if constexpr (std::is_same_v<T, CancelOrder>) {
          return cancel(cmd);
        } else {
          return replace(cmd).transform([](const ExecutionReport&) {});
        }
      },
      command);
}

Expected<void> MatchingEngine::validate(const NewOrder& order) const {
  if (!is_valid_quantity(order.quantity)) return fail(ErrorCode::kInvalidQuantity);
  if (order.type == OrderType::kLimit && !is_valid_price(order.price)) {
    return fail(ErrorCode::kInvalidPrice);
  }
  if (order.post_only &&
      (order.type == OrderType::kMarket || order.time_in_force != TimeInForce::kGoodTillCancel)) {
    return fail(ErrorCode::kInvalidOrder, "post-only orders must be GTC limit orders");
  }
  if (book_.contains(order.id)) {
    return fail(ErrorCode::kDuplicateOrderId, std::to_string(order.id.value()));
  }
  return {};
}

Quantity MatchingEngine::fillable_quantity(const NewOrder& order,
                                           std::optional<Price> limit) const {
  const SelfTradePrevention stp = config_.self_trade_prevention;
  if (stp == SelfTradePrevention::kNone) {
    return book_.executable_quantity(order.side, limit, order.quantity);
  }
  // Mirror execute_aggressor(): own orders are either removed without
  // trading (cancel-resting) or end matching altogether (the other modes).
  const LiquidityDecision on_own_order = stp == SelfTradePrevention::kCancelResting
                                             ? LiquidityDecision::kSkip
                                             : LiquidityDecision::kStop;
  return book_.executable_quantity_if(
      order.side, limit, order.quantity, [&](const RestingOrder& resting) {
        return resting.account == order.account ? on_own_order : LiquidityDecision::kCount;
      });
}

ExecutionReport MatchingEngine::execute_aggressor(const Aggressor& aggressor, Quantity quantity) {
  const Side resting_side = opposite(aggressor.side);
  const SelfTradePrevention stp = config_.self_trade_prevention;
  Quantity remaining = quantity;
  bool aggressor_killed = false;

  while (remaining > kZeroQuantity) {
    const RestingOrder* best = book_.best(resting_side);
    if (best == nullptr) break;
    if (aggressor.type == OrderType::kLimit &&
        !crosses(aggressor.side, aggressor.limit, best->price)) {
      break;
    }

    if (stp != SelfTradePrevention::kNone && best->account == aggressor.account) {
      if (stp == SelfTradePrevention::kCancelResting || stp == SelfTradePrevention::kCancelBoth) {
        auto removed = book_.remove(best->id);  // invalidates `best`
        LOBSTER_ASSERT(removed.has_value(), "best order missing during STP");
        emit(OrderCancelled{removed->id, removed->remaining, CancelReason::kSelfTrade});
      }
      if (stp == SelfTradePrevention::kCancelAggressor || stp == SelfTradePrevention::kCancelBoth) {
        aggressor_killed = true;
        break;
      }
      continue;
    }

    const Quantity fill = std::min(remaining, best->remaining);
    const OrderId resting_id = best->id;
    const Price trade_price = best->price;
    (void)book_.fill_best(resting_side, fill);  // invalidates `best`
    remaining -= fill;

    ++stats_.trades;
    stats_.volume += fill;
    emit(Trade{aggressor.id, resting_id, aggressor.side, trade_price, fill});
  }

  const Quantity filled = quantity - remaining;
  if (remaining == kZeroQuantity) {
    return ExecutionReport{aggressor.id, OrderStatus::kFilled, filled, kZeroQuantity};
  }

  const bool rests = !aggressor_killed && aggressor.type == OrderType::kLimit &&
                     aggressor.time_in_force == TimeInForce::kGoodTillCancel;
  if (!rests) {
    emit(OrderCancelled{
        aggressor.id, remaining,
        aggressor_killed ? CancelReason::kSelfTrade : CancelReason::kUnfilledImmediate});
    return ExecutionReport{aggressor.id, OrderStatus::kCancelled, filled, kZeroQuantity};
  }

  // The rested event's sequence number doubles as the time-priority stamp.
  const SequenceNumber priority{sequence_.value() + 1};
  const auto added = book_.add(RestingOrder{aggressor.id, aggressor.account, aggressor.side,
                                            aggressor.limit, remaining, priority});
  LOBSTER_ASSERT(added.has_value(), "validated order failed to rest");
  emit(OrderRested{aggressor.id, aggressor.side, aggressor.limit, remaining});
  return ExecutionReport{
      aggressor.id, filled == kZeroQuantity ? OrderStatus::kResting : OrderStatus::kPartiallyFilled,
      filled, remaining};
}

Unexpected<Error> MatchingEngine::reject(OrderId id, Error error) {
  ++stats_.rejects;
  emit(OrderRejected{id, error.code});
  return Unexpected<Error>{std::move(error)};
}

void MatchingEngine::emit(const EventBody& body) {
  sequence_ = SequenceNumber{sequence_.value() + 1};
  if (sink_ != nullptr) sink_->on_event(Event{sequence_, body});
}

}  // namespace lobster
