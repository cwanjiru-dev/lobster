#include "lobster/engine/matching_engine.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "support/printers.hpp"

namespace lobster {
namespace {

NewOrder limit(std::uint64_t id, Side side, std::int64_t price, std::int64_t qty,
               TimeInForce tif = TimeInForce::kGoodTillCancel, std::uint32_t account = 1) {
  NewOrder o;
  o.id = OrderId{id};
  o.account = AccountId{account};
  o.side = side;
  o.type = OrderType::kLimit;
  o.price = Price{price};
  o.quantity = Quantity{qty};
  o.time_in_force = tif;
  return o;
}

NewOrder market(std::uint64_t id, Side side, std::int64_t qty,
                TimeInForce tif = TimeInForce::kImmediateOrCancel) {
  NewOrder o = limit(id, side, 0, qty, tif);
  o.type = OrderType::kMarket;
  return o;
}

class EngineTest : public ::testing::Test {
 protected:
  EngineTest() : engine(EngineConfig{}, &sink) {}

  ExecutionReport ok(const NewOrder& o) {
    auto r = engine.submit(o);
    EXPECT_TRUE(r.has_value()) << "order " << o.id.value() << ": "
                               << (r ? "" : r.error().describe());
    return r ? *r : ExecutionReport{};
  }

  void rest(std::uint64_t id, Side side, std::int64_t price, std::int64_t qty) {
    EXPECT_EQ(ok(limit(id, side, price, qty)).status, OrderStatus::kResting);
  }

  std::vector<Trade> trades() const { return sink.of_type<Trade>(); }

  void TearDown() override {
    const auto valid = engine.book().validate();
    EXPECT_TRUE(valid.has_value()) << (valid ? "" : valid.error().describe());
    // Sequence numbers are gap-free and start at 1.
    std::uint64_t expected = 1;
    for (const Event& e : sink.events()) EXPECT_EQ(e.sequence.value(), expected++);
    EXPECT_EQ(engine.last_sequence().value(), sink.events().size());
  }

  RecordingSink sink;
  MatchingEngine engine;
};

// ------------------------------------------------------------------ resting

TEST_F(EngineTest, NonCrossingLimitRests) {
  const auto report = ok(limit(1, Side::kBuy, 100, 10));
  EXPECT_EQ(report,
            (ExecutionReport{OrderId{1}, OrderStatus::kResting, kZeroQuantity, Quantity{10}}));
  ASSERT_EQ(sink.events().size(), 2U);
  EXPECT_TRUE(std::holds_alternative<OrderAccepted>(sink.events()[0].body));
  EXPECT_EQ(std::get<OrderRested>(sink.events()[1].body),
            (OrderRested{OrderId{1}, Side::kBuy, Price{100}, Quantity{10}}));
  EXPECT_EQ(engine.book().best_price(Side::kBuy), Price{100});
}

// ----------------------------------------------------------------- matching

TEST_F(EngineTest, CrossingLimitTradesAtRestingPrice) {
  rest(1, Side::kSell, 100, 10);
  const auto report = ok(limit(2, Side::kBuy, 105, 10));
  EXPECT_EQ(report.status, OrderStatus::kFilled);
  EXPECT_EQ(report.filled, Quantity{10});
  ASSERT_EQ(trades().size(), 1U);
  EXPECT_EQ(trades()[0], (Trade{OrderId{2}, OrderId{1}, Side::kBuy, Price{100}, Quantity{10}}));
  EXPECT_TRUE(engine.book().empty());
}

TEST_F(EngineTest, TimePriorityWithinLevel) {
  rest(1, Side::kSell, 100, 5);
  rest(2, Side::kSell, 100, 5);
  rest(3, Side::kSell, 100, 5);
  ok(limit(4, Side::kBuy, 100, 7));
  const auto t = trades();
  ASSERT_EQ(t.size(), 2U);
  EXPECT_EQ(t[0].resting, OrderId{1});
  EXPECT_EQ(t[0].quantity, Quantity{5});
  EXPECT_EQ(t[1].resting, OrderId{2});
  EXPECT_EQ(t[1].quantity, Quantity{2});
  EXPECT_EQ(engine.book().find(OrderId{2})->remaining, Quantity{3});
  EXPECT_EQ(engine.book().best(Side::kSell)->id, OrderId{2}) << "partially filled keeps priority";
}

TEST_F(EngineTest, PriceBeatsTime) {
  rest(1, Side::kBuy, 99, 5);
  rest(2, Side::kBuy, 100, 5);
  ok(limit(3, Side::kSell, 99, 5));
  ASSERT_EQ(trades().size(), 1U);
  EXPECT_EQ(trades()[0].resting, OrderId{2});
  EXPECT_EQ(trades()[0].price, Price{100});
}

TEST_F(EngineTest, SweepsLevelsAndRestsRemainderAtLimit) {
  rest(1, Side::kSell, 100, 5);
  rest(2, Side::kSell, 101, 5);
  rest(3, Side::kSell, 103, 5);
  const auto report = ok(limit(4, Side::kBuy, 102, 20));
  EXPECT_EQ(report.status, OrderStatus::kPartiallyFilled);
  EXPECT_EQ(report.filled, Quantity{10});
  EXPECT_EQ(report.resting, Quantity{10});
  EXPECT_EQ(engine.book().best_price(Side::kBuy), Price{102});
  EXPECT_EQ(engine.book().best_price(Side::kSell), Price{103});
  EXPECT_EQ(sink.last<OrderRested>().value().quantity, Quantity{10});
}

// --------------------------------------------------------------------- IOC

TEST_F(EngineTest, IocPartialFillCancelsRemainder) {
  rest(1, Side::kSell, 100, 4);
  const auto report = ok(limit(2, Side::kBuy, 100, 10, TimeInForce::kImmediateOrCancel));
  EXPECT_EQ(report,
            (ExecutionReport{OrderId{2}, OrderStatus::kCancelled, Quantity{4}, kZeroQuantity}));
  const auto cancels = sink.of_type<OrderCancelled>();
  ASSERT_EQ(cancels.size(), 1U);
  EXPECT_EQ(cancels[0],
            (OrderCancelled{OrderId{2}, Quantity{6}, CancelReason::kUnfilledImmediate}));
  EXPECT_TRUE(engine.book().empty());
}

TEST_F(EngineTest, IocWithNoLiquidityIsCancelledNotRejected) {
  const auto report = ok(limit(1, Side::kBuy, 100, 10, TimeInForce::kImmediateOrCancel));
  EXPECT_EQ(report.status, OrderStatus::kCancelled);
  EXPECT_EQ(report.filled, kZeroQuantity);
  EXPECT_TRUE(engine.book().empty());
}

// --------------------------------------------------------------------- FOK

TEST_F(EngineTest, FokRejectedWhenLiquidityInsufficientAndBookUntouched) {
  rest(1, Side::kSell, 100, 5);
  rest(2, Side::kSell, 101, 4);
  const auto hash = engine.book().state_hash();
  const auto r = engine.submit(limit(3, Side::kBuy, 101, 10, TimeInForce::kFillOrKill));
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kInsufficientLiquidity);
  EXPECT_EQ(engine.book().state_hash(), hash);
  EXPECT_TRUE(trades().empty());
}

TEST_F(EngineTest, FokRespectsLimitPrice) {
  rest(1, Side::kSell, 100, 5);
  rest(2, Side::kSell, 102, 5);
  const auto r = engine.submit(limit(3, Side::kBuy, 101, 10, TimeInForce::kFillOrKill));
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kInsufficientLiquidity);
}

TEST_F(EngineTest, FokExactFill) {
  rest(1, Side::kSell, 100, 5);
  rest(2, Side::kSell, 101, 5);
  const auto report = ok(limit(3, Side::kBuy, 101, 10, TimeInForce::kFillOrKill));
  EXPECT_EQ(report.status, OrderStatus::kFilled);
  EXPECT_EQ(trades().size(), 2U);
  EXPECT_TRUE(engine.book().empty());
}

// ------------------------------------------------------------------ market

TEST_F(EngineTest, MarketOrderOnEmptySideRejected) {
  const auto r = engine.submit(market(1, Side::kBuy, 10));
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kNoLiquidity);
  ASSERT_EQ(sink.of_type<OrderRejected>().size(), 1U);
}

TEST_F(EngineTest, MarketOrderSweepsAnyPriceAndCancelsRemainder) {
  rest(1, Side::kBuy, 100, 3);
  rest(2, Side::kBuy, 50, 3);
  const auto report = ok(market(3, Side::kSell, 10));
  EXPECT_EQ(report.status, OrderStatus::kCancelled);
  EXPECT_EQ(report.filled, Quantity{6});
  ASSERT_EQ(trades().size(), 2U);
  EXPECT_EQ(trades()[1].price, Price{50});
  EXPECT_EQ(sink.of_type<OrderCancelled>().at(0).quantity, Quantity{4});
}

TEST_F(EngineTest, MarketOrderNeverRestsEvenIfGtc) {
  rest(1, Side::kBuy, 100, 3);
  const auto report = ok(market(2, Side::kSell, 5, TimeInForce::kGoodTillCancel));
  EXPECT_EQ(report.status, OrderStatus::kCancelled);
  EXPECT_TRUE(engine.book().empty());
}

TEST_F(EngineTest, MarketFillOrKill) {
  rest(1, Side::kBuy, 100, 3);
  EXPECT_EQ(engine.submit(market(2, Side::kSell, 5, TimeInForce::kFillOrKill)).error().code,
            ErrorCode::kInsufficientLiquidity);
  EXPECT_EQ(ok(market(3, Side::kSell, 3, TimeInForce::kFillOrKill)).status, OrderStatus::kFilled);
}

// --------------------------------------------------------------- post-only

TEST_F(EngineTest, PostOnlyRejectedIfItWouldCross) {
  rest(1, Side::kSell, 100, 5);
  NewOrder o = limit(2, Side::kBuy, 100, 5);
  o.post_only = true;
  const auto r = engine.submit(o);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kWouldCross);
  EXPECT_FALSE(engine.book().contains(OrderId{2}));
}

TEST_F(EngineTest, PostOnlyRestsWhenPassive) {
  rest(1, Side::kSell, 100, 5);
  NewOrder o = limit(2, Side::kBuy, 99, 5);
  o.post_only = true;
  EXPECT_EQ(ok(o).status, OrderStatus::kResting);
}

TEST_F(EngineTest, PostOnlyMustBeGtcLimit) {
  NewOrder ioc = limit(1, Side::kBuy, 99, 5, TimeInForce::kImmediateOrCancel);
  ioc.post_only = true;
  EXPECT_EQ(engine.submit(ioc).error().code, ErrorCode::kInvalidOrder);

  NewOrder mkt = market(2, Side::kBuy, 5);
  mkt.post_only = true;
  EXPECT_EQ(engine.submit(mkt).error().code, ErrorCode::kInvalidOrder);
}

// -------------------------------------------------------------- validation

TEST_F(EngineTest, RejectsInvalidInput) {
  EXPECT_EQ(engine.submit(limit(1, Side::kBuy, 100, 0)).error().code, ErrorCode::kInvalidQuantity);
  EXPECT_EQ(engine.submit(limit(2, Side::kBuy, 0, 10)).error().code, ErrorCode::kInvalidPrice);
  EXPECT_EQ(engine.submit(limit(3, Side::kBuy, kMaxPrice.value() + 1, 10)).error().code,
            ErrorCode::kInvalidPrice);
  EXPECT_EQ(engine.submit(limit(4, Side::kBuy, 100, kMaxQuantity.value() + 1)).error().code,
            ErrorCode::kInvalidQuantity);
  EXPECT_EQ(engine.stats().rejects, 4U);
  EXPECT_EQ(sink.of_type<OrderRejected>().size(), 4U);
  EXPECT_TRUE(engine.book().empty());
}

TEST_F(EngineTest, RejectsDuplicateLiveIdButAllowsReuseAfterDone) {
  rest(1, Side::kBuy, 100, 5);
  EXPECT_EQ(engine.submit(limit(1, Side::kBuy, 99, 5)).error().code, ErrorCode::kDuplicateOrderId);
  ASSERT_TRUE(engine.cancel(CancelOrder{OrderId{1}}));
  rest(1, Side::kBuy, 99, 5);  // documented: only live ids are checked
}

TEST_F(EngineTest, BoundaryValuesAccepted) {
  rest(1, Side::kBuy, kMinPrice.value(), kMaxQuantity.value());
  rest(2, Side::kSell, kMaxPrice.value(), kMaxQuantity.value());
  EXPECT_EQ(engine.book().depth(Side::kBuy, 1)[0].quantity, kMaxQuantity);
}

// ------------------------------------------------------------------ cancel

TEST_F(EngineTest, CancelReportsOpenQuantity) {
  rest(1, Side::kSell, 100, 10);
  ok(limit(2, Side::kBuy, 100, 4));
  ASSERT_TRUE(engine.cancel(CancelOrder{OrderId{1}}));
  EXPECT_EQ(sink.last<OrderCancelled>().value(),
            (OrderCancelled{OrderId{1}, Quantity{6}, CancelReason::kUserRequested}));
  EXPECT_TRUE(engine.book().empty());
}

TEST_F(EngineTest, CancelUnknownOrFilledFails) {
  EXPECT_EQ(engine.cancel(CancelOrder{OrderId{9}}).error().code, ErrorCode::kUnknownOrderId);
  rest(1, Side::kSell, 100, 5);
  ok(limit(2, Side::kBuy, 100, 5));
  EXPECT_EQ(engine.cancel(CancelOrder{OrderId{1}}).error().code, ErrorCode::kUnknownOrderId);
}

// ----------------------------------------------------------------- replace

TEST_F(EngineTest, ReplaceDownKeepsPriority) {
  rest(1, Side::kBuy, 100, 10);
  rest(2, Side::kBuy, 100, 10);
  const auto r = engine.replace(ReplaceOrder{OrderId{1}, Price{100}, Quantity{3}});
  ASSERT_TRUE(r);
  EXPECT_EQ(r->resting, Quantity{3});
  EXPECT_TRUE(sink.last<OrderReplaced>().value().priority_retained);
  EXPECT_EQ(engine.book().best(Side::kBuy)->id, OrderId{1});
}

TEST_F(EngineTest, ReplaceUpLosesPriority) {
  rest(1, Side::kBuy, 100, 10);
  rest(2, Side::kBuy, 100, 10);
  ASSERT_TRUE(engine.replace(ReplaceOrder{OrderId{1}, Price{100}, Quantity{11}}));
  EXPECT_FALSE(sink.last<OrderReplaced>().value().priority_retained);
  EXPECT_EQ(engine.book().best(Side::kBuy)->id, OrderId{2});
  EXPECT_EQ(engine.book().find(OrderId{1})->remaining, Quantity{11});
}

TEST_F(EngineTest, ReplacePriceChangeLosesPriorityAndCanTrade) {
  rest(1, Side::kSell, 105, 4);
  rest(2, Side::kBuy, 100, 10);
  const auto r = engine.replace(ReplaceOrder{OrderId{2}, Price{105}, Quantity{10}});
  ASSERT_TRUE(r);
  EXPECT_EQ(r->status, OrderStatus::kPartiallyFilled);
  EXPECT_EQ(r->filled, Quantity{4});
  ASSERT_EQ(trades().size(), 1U);
  EXPECT_EQ(trades()[0].aggressor, OrderId{2});
  EXPECT_EQ(engine.book().find(OrderId{2})->price, Price{105});
  EXPECT_EQ(engine.book().find(OrderId{2})->remaining, Quantity{6});
}

TEST_F(EngineTest, ReplaceValidatesBeforeTouchingTheBook) {
  rest(1, Side::kBuy, 100, 10);
  const auto hash = engine.book().state_hash();
  EXPECT_EQ(engine.replace(ReplaceOrder{OrderId{2}, Price{100}, Quantity{1}}).error().code,
            ErrorCode::kUnknownOrderId);
  EXPECT_EQ(engine.replace(ReplaceOrder{OrderId{1}, Price{0}, Quantity{1}}).error().code,
            ErrorCode::kInvalidPrice);
  EXPECT_EQ(engine.replace(ReplaceOrder{OrderId{1}, Price{100}, kZeroQuantity}).error().code,
            ErrorCode::kInvalidQuantity);
  EXPECT_EQ(engine.book().state_hash(), hash);
}

// ------------------------------------------------------------- bookkeeping

TEST_F(EngineTest, ExecuteDispatchesEveryCommandKind) {
  ASSERT_TRUE(engine.execute(limit(1, Side::kBuy, 100, 10)));
  ASSERT_TRUE(engine.execute(ReplaceOrder{OrderId{1}, Price{100}, Quantity{5}}));
  ASSERT_TRUE(engine.execute(CancelOrder{OrderId{1}}));
  EXPECT_EQ(engine.execute(CancelOrder{OrderId{1}}).error().code, ErrorCode::kUnknownOrderId);
  EXPECT_EQ(engine.stats().commands, 4U);
}

TEST_F(EngineTest, StatsTrackTradesAndVolume) {
  rest(1, Side::kSell, 100, 5);
  rest(2, Side::kSell, 101, 5);
  ok(limit(3, Side::kBuy, 101, 8));
  EXPECT_EQ(engine.stats().trades, 2U);
  EXPECT_EQ(engine.stats().volume, Quantity{8});
}

// --------------------------------------------------- self-trade prevention

class SelfTradeTest : public ::testing::Test {
 protected:
  void make_engine(SelfTradePrevention mode) {
    engine = std::make_unique<MatchingEngine>(EngineConfig{mode}, &sink);
  }
  ExecutionReport submit(const NewOrder& o) {
    auto r = engine->submit(o);
    EXPECT_TRUE(r.has_value()) << (r ? "" : r.error().describe());
    return r ? *r : ExecutionReport{};
  }
  void TearDown() override {
    if (engine) {
      EXPECT_TRUE(engine->book().validate());
    }
  }

  static constexpr std::uint32_t kMe = 7;
  static constexpr std::uint32_t kOther = 8;
  RecordingSink sink;
  std::unique_ptr<MatchingEngine> engine;
};

TEST_F(SelfTradeTest, DisabledAllowsSelfTrade) {
  make_engine(SelfTradePrevention::kNone);
  submit(limit(1, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kMe));
  EXPECT_EQ(submit(limit(2, Side::kBuy, 100, 5, TimeInForce::kGoodTillCancel, kMe)).status,
            OrderStatus::kFilled);
  EXPECT_EQ(sink.of_type<Trade>().size(), 1U);
}

TEST_F(SelfTradeTest, CancelRestingSkipsOwnOrdersAndKeepsMatching) {
  make_engine(SelfTradePrevention::kCancelResting);
  submit(limit(1, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kMe));
  submit(limit(2, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kOther));
  const auto report = submit(limit(3, Side::kBuy, 100, 8, TimeInForce::kGoodTillCancel, kMe));

  EXPECT_EQ(report.status, OrderStatus::kPartiallyFilled);
  EXPECT_EQ(report.filled, Quantity{5});
  EXPECT_EQ(report.resting, Quantity{3});
  const auto cancels = sink.of_type<OrderCancelled>();
  ASSERT_EQ(cancels.size(), 1U);
  EXPECT_EQ(cancels[0], (OrderCancelled{OrderId{1}, Quantity{5}, CancelReason::kSelfTrade}));
  ASSERT_EQ(sink.of_type<Trade>().size(), 1U);
  EXPECT_EQ(sink.of_type<Trade>()[0].resting, OrderId{2});
  EXPECT_FALSE(engine->book().contains(OrderId{1}));
}

TEST_F(SelfTradeTest, CancelAggressorKeepsEarlierFillsAndRestingOrder) {
  make_engine(SelfTradePrevention::kCancelAggressor);
  submit(limit(1, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kOther));
  submit(limit(2, Side::kSell, 101, 5, TimeInForce::kGoodTillCancel, kMe));
  const auto report = submit(limit(3, Side::kBuy, 101, 8, TimeInForce::kGoodTillCancel, kMe));

  EXPECT_EQ(report,
            (ExecutionReport{OrderId{3}, OrderStatus::kCancelled, Quantity{5}, kZeroQuantity}));
  EXPECT_EQ(sink.last<OrderCancelled>().value(),
            (OrderCancelled{OrderId{3}, Quantity{3}, CancelReason::kSelfTrade}));
  EXPECT_TRUE(engine->book().contains(OrderId{2}));
  EXPECT_FALSE(engine->book().contains(OrderId{3})) << "a killed GTC remainder must not rest";
}

TEST_F(SelfTradeTest, CancelBothRemovesBoth) {
  make_engine(SelfTradePrevention::kCancelBoth);
  submit(limit(1, Side::kBuy, 100, 5, TimeInForce::kGoodTillCancel, kMe));
  const auto report = submit(limit(2, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kMe));
  EXPECT_EQ(report.status, OrderStatus::kCancelled);
  EXPECT_TRUE(engine->book().empty());
  const auto cancels = sink.of_type<OrderCancelled>();
  ASSERT_EQ(cancels.size(), 2U);
  EXPECT_EQ(cancels[0].id, OrderId{1});
  EXPECT_EQ(cancels[1].id, OrderId{2});
  EXPECT_TRUE(sink.of_type<Trade>().empty());
}

TEST_F(SelfTradeTest, OtherAccountsUnaffected) {
  for (const auto mode :
       {SelfTradePrevention::kCancelResting, SelfTradePrevention::kCancelAggressor,
        SelfTradePrevention::kCancelBoth}) {
    SCOPED_TRACE(std::string{to_string(mode)});
    sink.clear();
    make_engine(mode);
    submit(limit(1, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kOther));
    EXPECT_EQ(submit(limit(2, Side::kBuy, 100, 5, TimeInForce::kGoodTillCancel, kMe)).status,
              OrderStatus::kFilled);
  }
}

TEST_F(SelfTradeTest, ReplaceThatCrossesOwnOrderIsPrevented) {
  make_engine(SelfTradePrevention::kCancelAggressor);
  submit(limit(1, Side::kSell, 101, 5, TimeInForce::kGoodTillCancel, kMe));
  submit(limit(2, Side::kBuy, 100, 5, TimeInForce::kGoodTillCancel, kMe));
  const auto r = engine->replace(ReplaceOrder{OrderId{2}, Price{101}, Quantity{5}});
  ASSERT_TRUE(r);
  EXPECT_EQ(r->status, OrderStatus::kCancelled);
  EXPECT_FALSE(engine->book().contains(OrderId{2}));
  EXPECT_TRUE(engine->book().contains(OrderId{1}));
}

// Regression: the FOK liquidity pre-check counted the aggressor's own resting
// orders, which self-trade prevention removes instead of trading. The FOK was
// accepted, partially filled and then cancelled.
TEST_F(SelfTradeTest, FokIgnoresOwnLiquidityUnderCancelResting) {
  make_engine(SelfTradePrevention::kCancelResting);
  submit(limit(1, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kMe));
  submit(limit(2, Side::kSell, 101, 5, TimeInForce::kGoodTillCancel, kOther));
  const auto hash = engine->book().state_hash();

  const auto r = engine->submit(limit(3, Side::kBuy, 101, 10, TimeInForce::kFillOrKill, kMe));
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kInsufficientLiquidity);
  EXPECT_EQ(engine->book().state_hash(), hash) << "rejected FOK must have no side effects";

  // With enough third-party liquidity it fills, and the own order is still removed.
  submit(limit(4, Side::kSell, 101, 5, TimeInForce::kGoodTillCancel, kOther));
  EXPECT_EQ(submit(limit(5, Side::kBuy, 101, 10, TimeInForce::kFillOrKill, kMe)).status,
            OrderStatus::kFilled);
  EXPECT_FALSE(engine->book().contains(OrderId{1}));
}

TEST_F(SelfTradeTest, FokStopsCountingAtOwnOrderUnderCancelAggressor) {
  for (const auto mode :
       {SelfTradePrevention::kCancelAggressor, SelfTradePrevention::kCancelBoth}) {
    SCOPED_TRACE(std::string{to_string(mode)});
    make_engine(mode);
    submit(limit(1, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kOther));
    submit(limit(2, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kMe));
    submit(limit(3, Side::kSell, 100, 5, TimeInForce::kGoodTillCancel, kOther));
    // 15 crossing, but matching would halt at #2 after only 5.
    EXPECT_EQ(
        engine->submit(limit(4, Side::kBuy, 100, 10, TimeInForce::kFillOrKill, kMe)).error().code,
        ErrorCode::kInsufficientLiquidity);
    EXPECT_EQ(submit(limit(5, Side::kBuy, 100, 5, TimeInForce::kFillOrKill, kMe)).status,
              OrderStatus::kFilled);
  }
}

TEST(Engine, ReservationDoesNotChangeBehaviour) {
  MatchingEngine plain;
  MatchingEngine reserved{EngineConfig{SelfTradePrevention::kNone, 1024}};
  for (std::uint64_t id = 1; id <= 200; ++id) {
    const auto side = id % 2 == 0 ? Side::kBuy : Side::kSell;
    const auto price = static_cast<std::int64_t>(100 + (id % 7));
    const auto o = limit(id, side, price, static_cast<std::int64_t>(id % 13 + 1));
    EXPECT_EQ(plain.submit(o).has_value(), reserved.submit(o).has_value());
  }
  EXPECT_EQ(plain.book().state_hash(), reserved.book().state_hash());
  EXPECT_EQ(plain.last_sequence(), reserved.last_sequence());
}

TEST(Engine, WorksWithoutSink) {
  MatchingEngine engine;
  ASSERT_TRUE(engine.submit(limit(1, Side::kBuy, 100, 1)));
  ASSERT_TRUE(engine.submit(limit(2, Side::kSell, 100, 1)));
  EXPECT_TRUE(engine.book().empty());
  EXPECT_EQ(engine.last_sequence().value(), 4U);  // accepted, rested, accepted, trade
}

}  // namespace
}  // namespace lobster
