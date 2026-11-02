#include "lobster/book/price_level.hpp"

#include <gtest/gtest.h>

#include "support/printers.hpp"

namespace lobster {
namespace {

RestingOrder order(std::uint64_t id, std::int64_t qty) {
  return RestingOrder{OrderId{id}, AccountId{1},  Side::kBuy,
                      Price{100},  Quantity{qty}, SequenceNumber{id}};
}

TEST(PriceLevel, StartsEmpty) {
  const PriceLevel level{Price{100}};
  EXPECT_TRUE(level.empty());
  EXPECT_EQ(level.order_count(), 0U);
  EXPECT_EQ(level.total_quantity(), kZeroQuantity);
  EXPECT_EQ(level.price(), Price{100});
}

TEST(PriceLevel, FifoOrderAndTotals) {
  PriceLevel level{Price{100}};
  level.push_back(order(1, 10));
  level.push_back(order(2, 20));
  level.push_back(order(3, 5));
  EXPECT_EQ(level.order_count(), 3U);
  EXPECT_EQ(level.total_quantity(), Quantity{35});
  EXPECT_EQ(level.front().id, OrderId{1});
}

TEST(PriceLevel, ReduceAndEraseKeepTotalInSync) {
  PriceLevel level{Price{100}};
  level.push_back(order(1, 10));
  auto mid = level.push_back(order(2, 20));
  level.push_back(order(3, 5));

  level.reduce(mid, Quantity{15});
  EXPECT_EQ(mid->remaining, Quantity{5});
  EXPECT_EQ(level.total_quantity(), Quantity{20});

  level.erase(mid);
  EXPECT_EQ(level.order_count(), 2U);
  EXPECT_EQ(level.total_quantity(), Quantity{15});
  EXPECT_EQ(level.front().id, OrderId{1});
}

TEST(PriceLevelDeathTest, FrontOnEmptyAborts) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  PriceLevel level{Price{100}};
  EXPECT_DEATH((void)level.front(), "front\\(\\) on empty price level");
}

TEST(PriceLevelDeathTest, ReduceBeyondRemainingAborts) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  PriceLevel level{Price{100}};
  auto it = level.push_back(order(1, 10));
  EXPECT_DEATH(level.reduce(it, Quantity{11}), "reduce out of range");
}

}  // namespace
}  // namespace lobster
