#include "lobster/core/types.hpp"

#include <gtest/gtest.h>

#include <type_traits>
#include <unordered_set>

#include "support/printers.hpp"

namespace lobster {
namespace {

// Strong types must not be interchangeable or implicitly constructible.
static_assert(!std::is_convertible_v<std::int64_t, Price>);
static_assert(!std::is_convertible_v<Price, Quantity>);
static_assert(!std::is_convertible_v<Quantity, Price>);
static_assert(!std::is_convertible_v<OrderId, std::uint64_t>);
static_assert(std::is_trivially_copyable_v<Price>);
static_assert(sizeof(Price) == sizeof(std::int64_t));

template <typename T>
concept Addable = requires(T a, T b) { a + b; };
static_assert(Addable<Quantity>);
static_assert(!Addable<Price>, "prices are not summable");
static_assert(!Addable<OrderId>);

// The documented limits must keep notional arithmetic inside int64.
static_assert(kMaxPrice.value() <= std::numeric_limits<std::int64_t>::max() / kMaxQuantity.value());

TEST(Types, QuantityArithmetic) {
  Quantity q{10};
  q += Quantity{5};
  EXPECT_EQ(q, Quantity{15});
  q -= Quantity{15};
  EXPECT_EQ(q, kZeroQuantity);
  EXPECT_EQ(Quantity{3} + Quantity{4}, Quantity{7});
}

TEST(Types, Ordering) {
  EXPECT_LT(Price{1}, Price{2});
  EXPECT_GT(OrderId{9}, OrderId{3});
  EXPECT_EQ(AccountId{4}, AccountId{4});
}

TEST(Types, Hashable) {
  std::unordered_set<OrderId> ids{OrderId{1}, OrderId{2}, OrderId{1}};
  EXPECT_EQ(ids.size(), 2U);
}

TEST(Types, Crosses) {
  EXPECT_TRUE(crosses(Side::kBuy, Price{100}, Price{100}));
  EXPECT_TRUE(crosses(Side::kBuy, Price{101}, Price{100}));
  EXPECT_FALSE(crosses(Side::kBuy, Price{99}, Price{100}));
  EXPECT_TRUE(crosses(Side::kSell, Price{100}, Price{100}));
  EXPECT_TRUE(crosses(Side::kSell, Price{99}, Price{100}));
  EXPECT_FALSE(crosses(Side::kSell, Price{101}, Price{100}));
}

TEST(Types, Validation) {
  EXPECT_FALSE(is_valid_price(Price{0}));
  EXPECT_FALSE(is_valid_price(Price{-1}));
  EXPECT_TRUE(is_valid_price(kMinPrice));
  EXPECT_TRUE(is_valid_price(kMaxPrice));
  EXPECT_FALSE(is_valid_price(Price{kMaxPrice.value() + 1}));

  EXPECT_FALSE(is_valid_quantity(kZeroQuantity));
  EXPECT_FALSE(is_valid_quantity(Quantity{-3}));
  EXPECT_TRUE(is_valid_quantity(Quantity{1}));
  EXPECT_TRUE(is_valid_quantity(kMaxQuantity));
  EXPECT_FALSE(is_valid_quantity(Quantity{kMaxQuantity.value() + 1}));
}

TEST(Types, ToString) {
  EXPECT_EQ(to_string(Side::kBuy), "BUY");
  EXPECT_EQ(to_string(opposite(Side::kBuy)), "SELL");
  EXPECT_EQ(to_string(OrderType::kMarket), "MARKET");
  EXPECT_EQ(to_string(TimeInForce::kFillOrKill), "FOK");
}

}  // namespace
}  // namespace lobster
