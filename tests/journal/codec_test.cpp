#include "lobster/journal/codec.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "support/printers.hpp"

namespace lobster::journal {
namespace {

Command parse_ok(std::string_view line) {
  auto r = parse_command(line);
  EXPECT_TRUE(r.has_value()) << line << " -> " << (r ? "" : r.error().describe());
  EXPECT_TRUE(r && r->has_value()) << line;
  return r && *r ? **r : Command{};
}

ErrorCode parse_err(std::string_view line) {
  auto r = parse_command(line);
  EXPECT_FALSE(r.has_value()) << "expected failure for: " << line;
  return r ? ErrorCode{} : r.error().code;
}

TEST(Codec, ParsesNewLimitOrder) {
  const auto cmd = parse_ok("NEW 17 3 SELL LIMIT 10050 250 IOC");
  const auto& o = std::get<NewOrder>(cmd);
  EXPECT_EQ(o.id, OrderId{17});
  EXPECT_EQ(o.account, AccountId{3});
  EXPECT_EQ(o.side, Side::kSell);
  EXPECT_EQ(o.type, OrderType::kLimit);
  EXPECT_EQ(o.price, Price{10050});
  EXPECT_EQ(o.quantity, Quantity{250});
  EXPECT_EQ(o.time_in_force, TimeInForce::kImmediateOrCancel);
  EXPECT_FALSE(o.post_only);
}

TEST(Codec, ParsesPostOnlyAndMarket) {
  EXPECT_TRUE(std::get<NewOrder>(parse_ok("NEW 1 1 BUY LIMIT 100 5 GTC POST_ONLY")).post_only);
  EXPECT_EQ(std::get<NewOrder>(parse_ok("NEW 2 1 BUY MARKET 0 5 FOK")).type, OrderType::kMarket);
}

TEST(Codec, ParsesCancelAndReplace) {
  EXPECT_EQ(std::get<CancelOrder>(parse_ok("CANCEL 99")).id, OrderId{99});
  EXPECT_EQ(std::get<ReplaceOrder>(parse_ok("REPLACE 5 101 7")),
            (ReplaceOrder{OrderId{5}, Price{101}, Quantity{7}}));
}

TEST(Codec, ToleratesExtraWhitespaceAndCrlf) {
  EXPECT_EQ(std::get<CancelOrder>(parse_ok("  CANCEL\t\t42  \r")).id, OrderId{42});
}

TEST(Codec, SkipsBlankAndCommentLines) {
  for (const std::string_view line :
       {"", "   ", "\r", "# header", "   # indented comment",
        "# a long comment with many more than ten whitespace separated words in it"}) {
    const auto r = parse_command(line);
    ASSERT_TRUE(r.has_value()) << line;
    EXPECT_FALSE(r->has_value()) << line;
  }
}

TEST(Codec, RejectsMalformedInput) {
  const std::vector<std::string_view> bad = {
      "HELLO 1",                                      // unknown verb
      "new 1 1 BUY LIMIT 100 5 GTC",                  // verbs are case-sensitive
      "CANCEL",                                       // missing id
      "CANCEL 1 2",                                   // trailing token
      "CANCEL -1",                                    // unsigned id
      "CANCEL 1x",                                    // garbage suffix
      "CANCEL 18446744073709551616",                  // id overflow (2^64)
      "NEW 1 1 BUY LIMIT 100 5",                      // missing tif
      "NEW 1 1 HOLD LIMIT 100 5 GTC",                 // bad side
      "NEW 1 1 BUY STOP 100 5 GTC",                   // bad type
      "NEW 1 1 BUY LIMIT 100 5 DAY",                  // bad tif
      "NEW 1 1 BUY LIMIT 100 5 GTC ICEBERG",          // bad flag
      "NEW 1 4294967296 BUY LIMIT 100 5 GTC",         // account overflow (2^32)
      "NEW 1 1 BUY LIMIT 9223372036854775808 5 GTC",  // price overflow
      "NEW 1 1 BUY LIMIT 1.5 5 GTC",                  // fractional price
      "NEW 1 1 BUY MARKET 100 5 IOC",                 // market with price
      "REPLACE 1 100",                                // missing qty
      "A B C D E F G H I J K",                        // too many tokens
  };
  for (const auto line : bad) EXPECT_EQ(parse_err(line), ErrorCode::kParseError) << line;
}

TEST(Codec, ErrorMessagesNameTheToken) {
  const auto r = parse_command("NEW 1 1 BUY LIMIT abc 5 GTC");
  ASSERT_FALSE(r);
  EXPECT_NE(r.error().message.find("'abc'"), std::string::npos) << r.error().message;
}

TEST(Codec, NegativeQuantityIsSyntacticallyValid) {
  // Range checks are the engine's job; the codec only checks syntax.
  EXPECT_EQ(std::get<NewOrder>(parse_ok("NEW 1 1 BUY LIMIT 100 -5 GTC")).quantity, Quantity{-5});
}

TEST(Codec, RoundTripsEveryCommandShape) {
  const std::vector<std::string> lines = {
      "NEW 1 2 BUY LIMIT 100 5 GTC",
      "NEW 18446744073709551615 4294967295 SELL LIMIT 1000000000 1000000000 FOK",
      "NEW 3 0 SELL MARKET 0 9 IOC",
      "NEW 4 1 BUY LIMIT 99 1 GTC POST_ONLY",
      "CANCEL 7",
      "REPLACE 8 120 30",
  };
  for (const auto& line : lines) {
    const Command cmd = parse_ok(line);
    EXPECT_EQ(format_command(cmd), line);
    EXPECT_EQ(parse_ok(format_command(cmd)), cmd);
  }
}

TEST(Codec, FormatNormalisesMarketPrice) {
  NewOrder o;
  o.id = OrderId{1};
  o.type = OrderType::kMarket;
  o.price = Price{555};
  o.quantity = Quantity{1};
  o.time_in_force = TimeInForce::kImmediateOrCancel;
  EXPECT_EQ(format_command(o), "NEW 1 0 BUY MARKET 0 1 IOC");
}

TEST(Codec, FormatsEveryEventKind) {
  const auto s = [](std::uint64_t seq, EventBody body) {
    return format_event(Event{SequenceNumber{seq}, std::move(body)});
  };
  EXPECT_EQ(s(1, OrderAccepted{OrderId{1}, Side::kBuy, Price{100}, Quantity{5}}),
            "1 ACCEPTED 1 BUY 100 5");
  EXPECT_EQ(s(2, OrderRejected{OrderId{2}, ErrorCode::kWouldCross}), "2 REJECTED 2 would_cross");
  EXPECT_EQ(s(3, Trade{OrderId{3}, OrderId{1}, Side::kSell, Price{100}, Quantity{2}}),
            "3 TRADE 3 1 SELL 100 2");
  EXPECT_EQ(s(4, OrderRested{OrderId{4}, Side::kSell, Price{101}, Quantity{3}}),
            "4 RESTED 4 SELL 101 3");
  EXPECT_EQ(s(5, OrderCancelled{OrderId{4}, Quantity{3}, CancelReason::kUserRequested}),
            "5 CANCELLED 4 3 USER");
  EXPECT_EQ(s(6, OrderReplaced{OrderId{1}, Price{99}, Quantity{4}, false}),
            "6 REPLACED 1 99 4 LOST");
}

}  // namespace
}  // namespace lobster::journal
