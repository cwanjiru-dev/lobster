#include "lobster/journal/journal.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>

#include "lobster/journal/codec.hpp"

#include "support/printers.hpp"

namespace lobster::journal {
namespace {

constexpr std::string_view kSession = R"(# lobster journal
NEW 1 1 SELL LIMIT 101 10 GTC
NEW 2 2 SELL LIMIT 102 10 GTC
NEW 3 3 BUY LIMIT 99 5 GTC

NEW 4 3 BUY LIMIT 101 4 IOC
REPLACE 2 101 6
CANCEL 3
CANCEL 3
NEW 5 4 BUY MARKET 0 20 IOC
)";

TEST(Replay, AppliesCommandsAndCountsRejects) {
  std::istringstream in{std::string{kSession}};
  RecordingSink sink;
  MatchingEngine engine{EngineConfig{}, &sink};
  const auto summary = replay(in, engine);
  ASSERT_TRUE(summary) << summary.error().describe();
  EXPECT_EQ(*summary, (ReplaySummary{10, 8, 1}));  // second CANCEL 3 is rejected
  EXPECT_TRUE(engine.book().empty());
  // IOC takes 4 from #1; the market order then sweeps #1 (6) and the
  // re-queued #2 (6) and cancels its remaining 8.
  EXPECT_EQ(engine.stats().volume, Quantity{16});
}

TEST(Replay, IsDeterministic) {
  auto run = [] {
    std::istringstream in{std::string{kSession}};
    RecordingSink sink;
    MatchingEngine engine{EngineConfig{}, &sink};
    EXPECT_TRUE(replay(in, engine));
    return sink.events();
  };
  EXPECT_EQ(run(), run());
}

TEST(Replay, StopsAtFirstParseErrorWithLineNumber) {
  std::istringstream in{"NEW 1 1 BUY LIMIT 100 5 GTC\n# ok\nNEW 2 1 BUY LIMIT x 5 GTC\nCANCEL 1\n"};
  MatchingEngine engine;
  const auto r = replay(in, engine);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kParseError);
  EXPECT_TRUE(r.error().message.starts_with("line 3:")) << r.error().message;
  EXPECT_TRUE(engine.book().contains(OrderId{1})) << "lines before the error were applied";
}

TEST(Replay, EmptyInput) {
  std::istringstream in;
  MatchingEngine engine;
  EXPECT_EQ(*replay(in, engine), ReplaySummary{});
}

TEST(Replay, HandlesMissingTrailingNewline) {
  std::istringstream in{"NEW 1 1 BUY LIMIT 100 5 GTC"};
  MatchingEngine engine;
  EXPECT_EQ(replay(in, engine)->commands, 1U);
}

TEST(JournalWriter, RecordThenReplayReproducesState) {
  std::stringstream journal;
  JournalWriter writer{journal};
  MatchingEngine live;

  const Command commands[] = {
      NewOrder{OrderId{1}, AccountId{1}, Side::kSell, OrderType::kLimit, Price{100}, Quantity{5},
               TimeInForce::kGoodTillCancel, false},
      NewOrder{OrderId{2}, AccountId{2}, Side::kBuy, OrderType::kLimit, Price{99}, Quantity{5},
               TimeInForce::kGoodTillCancel, true},
      ReplaceOrder{OrderId{2}, Price{100}, Quantity{3}},
      CancelOrder{OrderId{42}},
  };
  for (const Command& c : commands) {
    ASSERT_TRUE(writer.append(c));
    (void)live.execute(c);
  }
  ASSERT_TRUE(writer.flush());
  EXPECT_EQ(writer.written(), 4U);

  MatchingEngine replayed;
  ASSERT_TRUE(replay(journal, replayed));
  EXPECT_EQ(replayed.book().state_hash(), live.book().state_hash());
  EXPECT_EQ(replayed.stats(), live.stats());
  EXPECT_EQ(replayed.last_sequence(), live.last_sequence());
}

TEST(JournalWriter, ReportsFailedStream) {
  std::ostringstream out;
  out.setstate(std::ios::badbit);
  JournalWriter writer{out};
  const auto r = writer.append(CancelOrder{OrderId{1}});
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::kIoError);
  EXPECT_EQ(writer.written(), 0U);
  EXPECT_EQ(writer.flush().error().code, ErrorCode::kIoError);
}

TEST(EventPrinter, WritesOneLinePerEvent) {
  std::ostringstream out;
  EventPrinter printer{out};
  MatchingEngine engine{EngineConfig{}, &printer};
  std::istringstream in{"NEW 1 1 SELL LIMIT 100 5 GTC\nNEW 2 2 BUY LIMIT 100 2 GTC\n"};
  ASSERT_TRUE(replay(in, engine));
  EXPECT_EQ(out.str(),
            "1 ACCEPTED 1 SELL 100 5\n"
            "2 RESTED 1 SELL 100 5\n"
            "3 ACCEPTED 2 BUY 100 2\n"
            "4 TRADE 2 1 BUY 100 2\n");
}

}  // namespace
}  // namespace lobster::journal
