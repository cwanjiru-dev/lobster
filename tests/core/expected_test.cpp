#include "lobster/core/expected.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "support/printers.hpp"

namespace lobster {
namespace {

Expected<int> parse_positive(int x) {
  if (x <= 0) return fail(ErrorCode::kInvalidQuantity, "must be positive");
  return x;
}

TEST(Expected, HoldsValue) {
  const Expected<int> e = parse_positive(7);
  ASSERT_TRUE(e.has_value());
  EXPECT_TRUE(static_cast<bool>(e));
  EXPECT_EQ(*e, 7);
  EXPECT_EQ(e.value(), 7);
  EXPECT_EQ(e.value_or(0), 7);
}

TEST(Expected, HoldsError) {
  const Expected<int> e = parse_positive(-1);
  ASSERT_FALSE(e.has_value());
  EXPECT_EQ(e.error().code, ErrorCode::kInvalidQuantity);
  EXPECT_EQ(e.error().message, "must be positive");
  EXPECT_EQ(e.value_or(42), 42);
  EXPECT_THROW((void)e.value(), BadExpectedAccess);
}

TEST(Expected, AndThenShortCircuitsOnError) {
  int calls = 0;
  auto doubled = [&](int v) -> Expected<int> {
    ++calls;
    return v * 2;
  };
  EXPECT_EQ(*parse_positive(3).and_then(doubled), 6);
  const auto bad = parse_positive(0).and_then(doubled);
  EXPECT_FALSE(bad.has_value());
  EXPECT_EQ(bad.error().code, ErrorCode::kInvalidQuantity);
  EXPECT_EQ(calls, 1);
}

TEST(Expected, TransformMapsValueAndPreservesError) {
  const auto s = parse_positive(5).transform([](int v) { return std::to_string(v); });
  static_assert(std::is_same_v<std::remove_cvref_t<decltype(s)>, Expected<std::string>>);
  EXPECT_EQ(*s, "5");

  const auto e = parse_positive(-5).transform([](int v) { return std::to_string(v); });
  EXPECT_EQ(e.error().code, ErrorCode::kInvalidQuantity);
}

TEST(Expected, TransformToVoid) {
  int seen = 0;
  const Expected<void> r = parse_positive(9).transform([&](int v) { seen = v; });
  EXPECT_TRUE(r.has_value());
  EXPECT_EQ(seen, 9);
}

TEST(Expected, MoveOnlyPayload) {
  Expected<std::unique_ptr<int>> e{std::make_unique<int>(11)};
  ASSERT_TRUE(e);
  std::unique_ptr<int> owned = std::move(e).value();
  ASSERT_NE(owned, nullptr);
  EXPECT_EQ(*owned, 11);
}

TEST(Expected, ArrowOperator) {
  const Expected<std::string> e{std::string{"abc"}};
  EXPECT_EQ(e->size(), 3U);
}

TEST(ExpectedVoid, SuccessAndFailure) {
  const Expected<void> ok{};
  EXPECT_TRUE(ok.has_value());
  EXPECT_NO_THROW(ok.value());

  const Expected<void> bad = fail(ErrorCode::kUnknownOrderId);
  ASSERT_FALSE(bad.has_value());
  EXPECT_EQ(bad.error().code, ErrorCode::kUnknownOrderId);
  EXPECT_THROW(bad.value(), BadExpectedAccess);
}

TEST(ExpectedVoid, AndThenChains) {
  const Expected<void> ok{};
  const auto next = ok.and_then([]() -> Expected<int> { return 1; });
  EXPECT_EQ(*next, 1);

  const Expected<void> bad = fail(ErrorCode::kIoError);
  const auto skipped = bad.and_then([]() -> Expected<int> { return 1; });
  EXPECT_EQ(skipped.error().code, ErrorCode::kIoError);
}

TEST(Error, DescribeIncludesCodeAndMessage) {
  EXPECT_EQ(Error(ErrorCode::kParseError, "line 3").describe(), "parse_error: line 3");
  EXPECT_EQ(Error(ErrorCode::kNoLiquidity).describe(), "no_liquidity");
}

TEST(Error, EqualityIgnoresMessage) {
  EXPECT_EQ(Error(ErrorCode::kIoError, "a"), Error(ErrorCode::kIoError, "b"));
  EXPECT_FALSE(Error(ErrorCode::kIoError) == Error(ErrorCode::kParseError));
}

TEST(ErrorDeathTest, ErrorOnValueAborts) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  const Expected<int> e{1};
  EXPECT_DEATH((void)e.error(), "error\\(\\) called on a value");
}

}  // namespace
}  // namespace lobster
