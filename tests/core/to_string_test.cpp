// Every enum's text form is part of lobster's observable output (journal
// event lines, CLI output, error descriptions), so each one is pinned here:
// all values distinct and none falling through to the "unknown" fallback.

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <string_view>

#include "lobster/core/error.hpp"
#include "lobster/engine/events.hpp"
#include "lobster/engine/matching_engine.hpp"

namespace lobster {
namespace {

template <typename Enum, typename... Values>
void expect_distinct_names(Values... values) {
  std::set<std::string_view> names;
  for (const Enum value : {values...}) {
    const std::string_view name = to_string(value);
    EXPECT_FALSE(name.empty());
    EXPECT_NE(name, "?");
    EXPECT_NE(name, "unknown_error");
    EXPECT_TRUE(names.insert(name).second) << "duplicate name: " << name;
  }
}

TEST(ToString, ErrorCodesAreDistinctAndStable) {
  expect_distinct_names<ErrorCode>(
      ErrorCode::kInvalidPrice, ErrorCode::kInvalidQuantity, ErrorCode::kInvalidOrder,
      ErrorCode::kDuplicateOrderId, ErrorCode::kUnknownOrderId, ErrorCode::kWouldCross,
      ErrorCode::kInsufficientLiquidity, ErrorCode::kNoLiquidity, ErrorCode::kParseError,
      ErrorCode::kIoError, ErrorCode::kInvariantViolation);

  // These strings appear in REJECTED event lines; changing them breaks
  // anything that parses lobster's output.
  EXPECT_EQ(to_string(ErrorCode::kInvalidOrder), "invalid_order");
  EXPECT_EQ(to_string(ErrorCode::kDuplicateOrderId), "duplicate_order_id");
  EXPECT_EQ(to_string(ErrorCode::kInsufficientLiquidity), "insufficient_liquidity");
  EXPECT_EQ(to_string(ErrorCode::kIoError), "io_error");
  EXPECT_EQ(to_string(ErrorCode::kInvariantViolation), "invariant_violation");
}

TEST(ToString, EngineEnumsAreDistinct) {
  expect_distinct_names<CancelReason>(CancelReason::kUserRequested,
                                      CancelReason::kUnfilledImmediate, CancelReason::kSelfTrade);
  expect_distinct_names<OrderStatus>(OrderStatus::kResting, OrderStatus::kPartiallyFilled,
                                     OrderStatus::kFilled, OrderStatus::kCancelled);
  expect_distinct_names<SelfTradePrevention>(
      SelfTradePrevention::kNone, SelfTradePrevention::kCancelResting,
      SelfTradePrevention::kCancelAggressor, SelfTradePrevention::kCancelBoth);
  expect_distinct_names<TimeInForce>(TimeInForce::kGoodTillCancel, TimeInForce::kImmediateOrCancel,
                                     TimeInForce::kFillOrKill);
}

TEST(ToString, CliFacingNames) {
  EXPECT_EQ(to_string(CancelReason::kSelfTrade), "SELF_TRADE");
  EXPECT_EQ(to_string(OrderStatus::kPartiallyFilled), "PARTIALLY_FILLED");
  EXPECT_EQ(to_string(SelfTradePrevention::kCancelAggressor), "cancel-aggressor");
}

}  // namespace
}  // namespace lobster
