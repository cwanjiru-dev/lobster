#include "lobster/book/order_book.hpp"

#include <gtest/gtest.h>

#include <vector>

#include "support/printers.hpp"

namespace lobster {
namespace {

RestingOrder make(std::uint64_t id, Side side, std::int64_t price, std::int64_t qty,
                  std::uint32_t account = 1) {
  return RestingOrder{OrderId{id},  AccountId{account}, side,
                      Price{price}, Quantity{qty},      SequenceNumber{id}};
}

class OrderBookTest : public ::testing::Test {
 protected:
  void add(const RestingOrder& o) { ASSERT_TRUE(book.add(o).has_value()); }
  void TearDown() override {
    const auto ok = book.validate();
    EXPECT_TRUE(ok.has_value()) << (ok ? "" : ok.error().describe());
  }
  OrderBook book;
};

TEST_F(OrderBookTest, EmptyBook) {
  EXPECT_TRUE(book.empty());
  EXPECT_EQ(book.best(Side::kBuy), nullptr);
  EXPECT_EQ(book.best_price(Side::kSell), std::nullopt);
  EXPECT_TRUE(book.depth(Side::kBuy, 5).empty());
  EXPECT_EQ(book.level_count(Side::kSell), 0U);
}

TEST_F(OrderBookTest, BidsSortDescendingAsksAscending) {
  add(make(1, Side::kBuy, 99, 10));
  add(make(2, Side::kBuy, 101, 10));
  add(make(3, Side::kBuy, 100, 10));
  add(make(4, Side::kSell, 105, 10));
  add(make(5, Side::kSell, 103, 10));
  add(make(6, Side::kSell, 104, 10));

  EXPECT_EQ(book.best_price(Side::kBuy), Price{101});
  EXPECT_EQ(book.best_price(Side::kSell), Price{103});

  const auto bids = book.depth(Side::kBuy, 10);
  ASSERT_EQ(bids.size(), 3U);
  EXPECT_EQ(bids[0].price, Price{101});
  EXPECT_EQ(bids[2].price, Price{99});

  const auto asks = book.depth(Side::kSell, 2);
  ASSERT_EQ(asks.size(), 2U);
  EXPECT_EQ(asks[0].price, Price{103});
  EXPECT_EQ(asks[1].price, Price{104});
}

TEST_F(OrderBookTest, DepthAggregatesPerLevel) {
  add(make(1, Side::kSell, 100, 10));
  add(make(2, Side::kSell, 100, 15));
  add(make(3, Side::kSell, 101, 7));
  const auto asks = book.depth(Side::kSell, 5);
  ASSERT_EQ(asks.size(), 2U);
  EXPECT_EQ(asks[0], (LevelSummary{Price{100}, Quantity{25}, 2}));
  EXPECT_EQ(asks[1], (LevelSummary{Price{101}, Quantity{7}, 1}));
}

TEST_F(OrderBookTest, RejectsDuplicateIdAcrossSides) {
  add(make(1, Side::kBuy, 100, 10));
  const auto again = book.add(make(1, Side::kSell, 110, 5));
  ASSERT_FALSE(again);
  EXPECT_EQ(again.error().code, ErrorCode::kDuplicateOrderId);
  EXPECT_EQ(book.order_count(), 1U);
  EXPECT_EQ(book.level_count(Side::kSell), 0U) << "failed add must not leave an empty level";
}

TEST_F(OrderBookTest, RejectsInvalidPriceAndQuantity) {
  EXPECT_EQ(book.add(make(1, Side::kBuy, 0, 10)).error().code, ErrorCode::kInvalidPrice);
  EXPECT_EQ(book.add(make(2, Side::kBuy, kMaxPrice.value() + 1, 10)).error().code,
            ErrorCode::kInvalidPrice);
  EXPECT_EQ(book.add(make(3, Side::kBuy, 100, 0)).error().code, ErrorCode::kInvalidQuantity);
  EXPECT_EQ(book.add(make(4, Side::kBuy, 100, -5)).error().code, ErrorCode::kInvalidQuantity);
  EXPECT_TRUE(book.empty());
}

TEST_F(OrderBookTest, RemoveReturnsStateAndCleansUpLevel) {
  add(make(1, Side::kBuy, 100, 10));
  add(make(2, Side::kBuy, 100, 20));
  const auto removed = book.remove(OrderId{1});
  ASSERT_TRUE(removed);
  EXPECT_EQ(removed->remaining, Quantity{10});
  EXPECT_EQ(book.best(Side::kBuy)->id, OrderId{2});

  ASSERT_TRUE(book.remove(OrderId{2}));
  EXPECT_EQ(book.level_count(Side::kBuy), 0U);
  EXPECT_TRUE(book.empty());
}

TEST_F(OrderBookTest, RemoveUnknownFails) {
  const auto r = book.remove(OrderId{42});
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kUnknownOrderId);
}

TEST_F(OrderBookTest, RemoveFromMiddleOfQueuePreservesOrder) {
  for (std::uint64_t id = 1; id <= 5; ++id) add(make(id, Side::kSell, 100, 1));
  ASSERT_TRUE(book.remove(OrderId{3}));
  std::vector<std::uint64_t> ids;
  book.for_each_order(Side::kSell, [&](const RestingOrder& o) { ids.push_back(o.id.value()); });
  EXPECT_EQ(ids, (std::vector<std::uint64_t>{1, 2, 4, 5}));
}

TEST_F(OrderBookTest, ReduceToKeepsPriority) {
  add(make(1, Side::kBuy, 100, 10));
  add(make(2, Side::kBuy, 100, 10));
  ASSERT_TRUE(book.reduce_to(OrderId{1}, Quantity{4}));
  EXPECT_EQ(book.best(Side::kBuy)->id, OrderId{1});
  EXPECT_EQ(book.find(OrderId{1})->remaining, Quantity{4});
  EXPECT_EQ(book.depth(Side::kBuy, 1)[0].quantity, Quantity{14});
}

TEST_F(OrderBookTest, ReduceToSameQuantityIsNoOp) {
  add(make(1, Side::kBuy, 100, 10));
  EXPECT_TRUE(book.reduce_to(OrderId{1}, Quantity{10}));
  EXPECT_EQ(book.find(OrderId{1})->remaining, Quantity{10});
}

TEST_F(OrderBookTest, ReduceToRejectsIncreaseAndZero) {
  add(make(1, Side::kBuy, 100, 10));
  EXPECT_EQ(book.reduce_to(OrderId{1}, Quantity{11}).error().code, ErrorCode::kInvalidQuantity);
  EXPECT_EQ(book.reduce_to(OrderId{1}, kZeroQuantity).error().code, ErrorCode::kInvalidQuantity);
  EXPECT_EQ(book.reduce_to(OrderId{9}, Quantity{1}).error().code, ErrorCode::kUnknownOrderId);
}

TEST_F(OrderBookTest, FillBestPartialThenFull) {
  add(make(1, Side::kSell, 100, 10));
  add(make(2, Side::kSell, 100, 5));
  add(make(3, Side::kSell, 101, 8));

  RestingOrder after = book.fill_best(Side::kSell, Quantity{4});
  EXPECT_EQ(after.id, OrderId{1});
  EXPECT_EQ(after.remaining, Quantity{6});
  EXPECT_TRUE(book.contains(OrderId{1}));

  after = book.fill_best(Side::kSell, Quantity{6});
  EXPECT_EQ(after.remaining, kZeroQuantity);
  EXPECT_FALSE(book.contains(OrderId{1}));
  EXPECT_EQ(book.best(Side::kSell)->id, OrderId{2});

  after = book.fill_best(Side::kSell, Quantity{5});
  EXPECT_EQ(after.id, OrderId{2});
  EXPECT_EQ(book.best_price(Side::kSell), Price{101}) << "empty level must be dropped";
}

TEST_F(OrderBookTest, ExecutableQuantityRespectsLimitAndCap) {
  add(make(1, Side::kSell, 100, 10));
  add(make(2, Side::kSell, 101, 10));
  add(make(3, Side::kSell, 103, 10));

  EXPECT_EQ(book.executable_quantity(Side::kBuy, Price{99}, Quantity{100}), kZeroQuantity);
  EXPECT_EQ(book.executable_quantity(Side::kBuy, Price{100}, Quantity{100}), Quantity{10});
  EXPECT_EQ(book.executable_quantity(Side::kBuy, Price{102}, Quantity{100}), Quantity{20});
  EXPECT_EQ(book.executable_quantity(Side::kBuy, std::nullopt, Quantity{100}), Quantity{30});
  EXPECT_EQ(book.executable_quantity(Side::kBuy, std::nullopt, Quantity{15}), Quantity{15});
  EXPECT_EQ(book.executable_quantity(Side::kSell, std::nullopt, Quantity{15}), kZeroQuantity);
}

TEST_F(OrderBookTest, ExecutableQuantityIfAppliesDecisionsInPriorityOrder) {
  add(make(1, Side::kSell, 100, 10, /*account=*/1));
  add(make(2, Side::kSell, 100, 10, /*account=*/2));
  add(make(3, Side::kSell, 101, 10, /*account=*/1));
  add(make(4, Side::kSell, 102, 10, /*account=*/3));

  const auto for_account = [](std::uint32_t acct, LiquidityDecision verdict) {
    return [acct, verdict](const RestingOrder& o) {
      return o.account == AccountId{acct} ? verdict : LiquidityDecision::kCount;
    };
  };
  const Quantity cap{1000};
  EXPECT_EQ(book.executable_quantity_if(Side::kBuy, Price{101}, cap,
                                        for_account(1, LiquidityDecision::kCount)),
            Quantity{30});
  EXPECT_EQ(book.executable_quantity_if(Side::kBuy, Price{101}, cap,
                                        for_account(1, LiquidityDecision::kSkip)),
            Quantity{10});
  EXPECT_EQ(book.executable_quantity_if(Side::kBuy, std::nullopt, cap,
                                        for_account(2, LiquidityDecision::kStop)),
            Quantity{10});
  EXPECT_EQ(book.executable_quantity_if(Side::kBuy, std::nullopt, Quantity{25},
                                        for_account(9, LiquidityDecision::kStop)),
            Quantity{25});
}

TEST_F(OrderBookTest, StateHashIsOrderSensitive) {
  OrderBook a;
  OrderBook b;
  ASSERT_TRUE(a.add(make(1, Side::kBuy, 100, 10)));
  ASSERT_TRUE(a.add(make(2, Side::kBuy, 100, 10)));
  ASSERT_TRUE(b.add(make(2, Side::kBuy, 100, 10)));
  ASSERT_TRUE(b.add(make(1, Side::kBuy, 100, 10)));
  EXPECT_NE(a.state_hash(), b.state_hash()) << "queue order is part of the state";

  OrderBook c;
  ASSERT_TRUE(c.add(make(1, Side::kBuy, 100, 10)));
  ASSERT_TRUE(c.add(make(2, Side::kBuy, 100, 10)));
  EXPECT_EQ(a.state_hash(), c.state_hash());

  ASSERT_TRUE(c.reduce_to(OrderId{2}, Quantity{9}));
  EXPECT_NE(a.state_hash(), c.state_hash());
}

TEST_F(OrderBookTest, EmptyBooksHashEqualAndDifferFromNonEmpty) {
  OrderBook other;
  EXPECT_EQ(book.state_hash(), other.state_hash());
  add(make(1, Side::kSell, 100, 1));
  EXPECT_NE(book.state_hash(), other.state_hash());
}

TEST_F(OrderBookTest, MovedBookRemainsConsistent) {
  add(make(1, Side::kBuy, 100, 10));
  add(make(2, Side::kSell, 105, 10));
  const auto hash = book.state_hash();

  OrderBook moved{std::move(book)};
  EXPECT_EQ(moved.state_hash(), hash);
  ASSERT_TRUE(moved.validate());
  ASSERT_TRUE(moved.remove(OrderId{1}));  // exercises iterators that crossed the move
  ASSERT_TRUE(moved.validate());

  book = std::move(moved);  // restore for TearDown validation
  EXPECT_EQ(book.order_count(), 1U);
}

TEST(OrderBookValidate, DetectsCrossedBook) {
  OrderBook book;
  ASSERT_TRUE(book.add(make(1, Side::kBuy, 101, 1)));
  ASSERT_TRUE(book.add(make(2, Side::kSell, 100, 1)));
  const auto r = book.validate();
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kInvariantViolation);
}

TEST(OrderBookValidate, SamePriceOnBothSidesIsDistinct) {
  // Passive book allows this (the engine never produces it); removal must hit
  // the correct side's level.
  OrderBook book;
  ASSERT_TRUE(book.add(make(1, Side::kBuy, 100, 1)));
  ASSERT_TRUE(book.add(make(2, Side::kSell, 100, 1)));
  ASSERT_TRUE(book.remove(OrderId{2}));
  EXPECT_EQ(book.level_count(Side::kSell), 0U);
  EXPECT_EQ(book.level_count(Side::kBuy), 1U);
  EXPECT_TRUE(book.validate());
}

TEST(OrderBookDeathTest, FillBestOnEmptySideAborts) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  OrderBook book;
  EXPECT_DEATH((void)book.fill_best(Side::kBuy, Quantity{1}), "fill_best on empty side");
}

TEST(OrderBookDeathTest, OverfillAborts) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  OrderBook book;
  ASSERT_TRUE(book.add(make(1, Side::kBuy, 100, 3)));
  EXPECT_DEATH((void)book.fill_best(Side::kBuy, Quantity{4}), "fill quantity out of range");
}

}  // namespace
}  // namespace lobster
