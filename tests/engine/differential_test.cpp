// Differential and property-based tests for the matching engine.
//
// A deliberately naive reference model (flat vector, linear scans, no
// indexes) implements the same matching rules. Long random command streams
// are fed to both, and after *every* command we require identical results,
// identical trades and an identical book in priority order, plus the book's
// own internal invariants. The real engine's data structures (maps, intrusive
// queues, id index) are therefore checked against an implementation simple
// enough to verify by inspection.

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "lobster/engine/matching_engine.hpp"
#include "lobster/journal/codec.hpp"
#include "lobster/journal/journal.hpp"

#include "support/printers.hpp"

namespace lobster {
namespace {

// --------------------------------------------------------------------------
// Portable PRNG. std::uniform_int_distribution differs between standard
// libraries; SplitMix64 + modulo keeps seeds reproducible everywhere.
// --------------------------------------------------------------------------
class SplitMix64 {
 public:
  explicit SplitMix64(std::uint64_t seed) noexcept : state_(seed) {}
  std::uint64_t next() noexcept {
    std::uint64_t z = (state_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31U);
  }
  /// Uniform-ish integer in [lo, hi]; bias is irrelevant for testing.
  std::int64_t between(std::int64_t lo, std::int64_t hi) noexcept {
    const auto span = static_cast<std::uint64_t>(hi - lo) + 1U;
    return lo + static_cast<std::int64_t>(next() % span);
  }
  bool chance(int percent) noexcept { return between(1, 100) <= percent; }

 private:
  std::uint64_t state_;
};

// --------------------------------------------------------------------------
// Reference model
// --------------------------------------------------------------------------
struct ModelResult {
  std::optional<ErrorCode> error;
  std::vector<Trade> trades;
};

class ReferenceModel {
 public:
  explicit ReferenceModel(SelfTradePrevention stp = SelfTradePrevention::kNone) : stp_(stp) {}

  ModelResult submit(const NewOrder& o) {
    ModelResult r;
    const bool market = o.type == OrderType::kMarket;
    if (!is_valid_quantity(o.quantity)) return reject(r, ErrorCode::kInvalidQuantity);
    if (!market && !is_valid_price(o.price)) return reject(r, ErrorCode::kInvalidPrice);
    if (o.post_only && (market || o.time_in_force != TimeInForce::kGoodTillCancel)) {
      return reject(r, ErrorCode::kInvalidOrder);
    }
    if (find(o.id) != nullptr) return reject(r, ErrorCode::kDuplicateOrderId);

    const Price limit = market ? Price{} : o.price;
    if (o.post_only) {
      if (const RestingOrder* b = best(opposite(o.side)); b && crosses(o.side, limit, b->price)) {
        return reject(r, ErrorCode::kWouldCross);
      }
    }
    if (market && best(opposite(o.side)) == nullptr) return reject(r, ErrorCode::kNoLiquidity);
    if (o.time_in_force == TimeInForce::kFillOrKill) {
      Quantity available{};
      // Walk in priority order, applying the same STP outcome matching would.
      for (const RestingOrder& rest : side(opposite(o.side))) {
        if (!market && !crosses(o.side, limit, rest.price)) break;
        if (stp_ != SelfTradePrevention::kNone && rest.account == o.account) {
          if (stp_ == SelfTradePrevention::kCancelResting) continue;
          break;
        }
        available += rest.remaining;
      }
      if (available < o.quantity) return reject(r, ErrorCode::kInsufficientLiquidity);
    }
    ++seq_;  // accepted
    aggress(r, o.id, o.account, o.side, market, limit, o.time_in_force, o.quantity);
    return r;
  }

  ModelResult cancel(const CancelOrder& c) {
    ModelResult r;
    const auto it = locate(c.id);
    if (it == orders_.end()) return reject(r, ErrorCode::kUnknownOrderId);
    orders_.erase(it);
    ++seq_;
    return r;
  }

  ModelResult replace(const ReplaceOrder& c) {
    ModelResult r;
    const auto it = locate(c.id);
    if (it == orders_.end()) return reject(r, ErrorCode::kUnknownOrderId);
    if (!is_valid_price(c.price)) return reject(r, ErrorCode::kInvalidPrice);
    if (!is_valid_quantity(c.quantity)) return reject(r, ErrorCode::kInvalidQuantity);
    ++seq_;  // replaced
    if (c.price == it->price && c.quantity <= it->remaining) {
      it->remaining = c.quantity;
      return r;
    }
    const RestingOrder old = *it;
    orders_.erase(it);
    aggress(r, old.id, old.account, old.side, false, c.price, TimeInForce::kGoodTillCancel,
            c.quantity);
    return r;
  }

  /// All resting orders on `side` in priority order.
  [[nodiscard]] std::vector<RestingOrder> side(Side s) const {
    std::vector<RestingOrder> out;
    for (const RestingOrder& o : orders_) {
      if (o.side == s) out.push_back(o);
    }
    std::stable_sort(out.begin(), out.end(),
                     [&](const auto& a, const auto& b) { return better(a, b); });
    return out;
  }

  [[nodiscard]] std::vector<OrderId> live_ids() const {
    std::vector<OrderId> ids;
    for (const auto& o : orders_) ids.push_back(o.id);
    return ids;
  }

 private:
  static bool better(const RestingOrder& a, const RestingOrder& b) {
    if (a.price != b.price) return a.side == Side::kBuy ? a.price > b.price : a.price < b.price;
    return a.priority < b.priority;
  }

  ModelResult& reject(ModelResult& r, ErrorCode code) {
    ++seq_;
    r.error = code;
    return r;
  }

  std::vector<RestingOrder>::iterator locate(OrderId id) {
    return std::find_if(orders_.begin(), orders_.end(),
                        [&](const RestingOrder& o) { return o.id == id; });
  }
  const RestingOrder* find(OrderId id) {
    const auto it = locate(id);
    return it == orders_.end() ? nullptr : &*it;
  }
  RestingOrder* best(Side s) {
    RestingOrder* found = nullptr;
    for (RestingOrder& o : orders_) {
      if (o.side == s && (found == nullptr || better(o, *found))) found = &o;
    }
    return found;
  }

  void aggress(ModelResult& r, OrderId id, AccountId account, Side side, bool market, Price limit,
               TimeInForce tif, Quantity qty) {
    while (qty > kZeroQuantity) {
      RestingOrder* b = best(opposite(side));
      if (b == nullptr || (!market && !crosses(side, limit, b->price))) break;
      if (stp_ != SelfTradePrevention::kNone && b->account == account) {
        const bool cancel_resting =
            stp_ == SelfTradePrevention::kCancelResting || stp_ == SelfTradePrevention::kCancelBoth;
        const bool cancel_aggressor = stp_ == SelfTradePrevention::kCancelAggressor ||
                                      stp_ == SelfTradePrevention::kCancelBoth;
        if (cancel_resting) {
          orders_.erase(locate(b->id));
          ++seq_;
        }
        if (cancel_aggressor) {
          ++seq_;  // aggressor remainder cancelled
          return;
        }
        continue;
      }
      const Quantity fill = std::min(qty, b->remaining);
      r.trades.push_back(Trade{id, b->id, side, b->price, fill});
      ++seq_;
      qty -= fill;
      b->remaining -= fill;
      if (b->remaining == kZeroQuantity) orders_.erase(locate(b->id));
    }
    if (qty == kZeroQuantity) return;
    ++seq_;  // rested or cancelled
    if (!market && tif == TimeInForce::kGoodTillCancel) {
      orders_.push_back(RestingOrder{id, account, side, limit, qty, SequenceNumber{seq_}});
    }
  }

  SelfTradePrevention stp_;
  std::vector<RestingOrder> orders_;
  std::uint64_t seq_ = 0;
};

// --------------------------------------------------------------------------
// Random command generator
// --------------------------------------------------------------------------
class CommandGenerator {
 public:
  explicit CommandGenerator(std::uint64_t seed) : rng_(seed) {}

  Command next(const std::vector<OrderId>& live) {
    const auto roll = rng_.between(1, 100);
    if (roll <= 60 || live.empty()) return new_order(live);
    if (roll <= 80) return CancelOrder{pick_id(live)};
    return ReplaceOrder{pick_id(live), price(), quantity()};
  }

 private:
  NewOrder new_order(const std::vector<OrderId>& live) {
    NewOrder o;
    o.id = (!live.empty() && rng_.chance(2)) ? pick_id(live) : OrderId{++next_id_};
    o.account = AccountId{static_cast<std::uint32_t>(rng_.between(1, 4))};
    o.side = rng_.chance(50) ? Side::kBuy : Side::kSell;
    o.type = rng_.chance(8) ? OrderType::kMarket : OrderType::kLimit;
    o.price = o.type == OrderType::kMarket ? Price{0} : price();
    o.quantity = quantity();
    const auto tif = rng_.between(1, 100);
    o.time_in_force = tif <= 70   ? TimeInForce::kGoodTillCancel
                      : tif <= 88 ? TimeInForce::kImmediateOrCancel
                                  : TimeInForce::kFillOrKill;
    o.post_only = rng_.chance(10);
    return o;
  }

  OrderId pick_id(const std::vector<OrderId>& live) {
    if (rng_.chance(10)) return OrderId{static_cast<std::uint64_t>(rng_.between(1, 1'000'000))};
    return live[static_cast<std::size_t>(rng_.between(0, std::ssize(live) - 1))];
  }

  Price price() {
    if (rng_.chance(1)) return Price{rng_.chance(50) ? 0 : kMaxPrice.value() + 1};
    return Price{rng_.between(990, 1010)};  // narrow band => lots of crossing
  }

  Quantity quantity() {
    if (rng_.chance(1)) return Quantity{rng_.chance(50) ? 0 : -7};
    return Quantity{rng_.between(1, 40)};
  }

  SplitMix64 rng_;
  std::uint64_t next_id_ = 0;
};

// --------------------------------------------------------------------------
// Harness
// --------------------------------------------------------------------------
std::vector<RestingOrder> engine_side(const OrderBook& book, Side s) {
  std::vector<RestingOrder> out;
  book.for_each_order(s, [&](const RestingOrder& o) { out.push_back(o); });
  return out;
}

void expect_same_orders(const std::vector<RestingOrder>& actual,
                        const std::vector<RestingOrder>& expected, std::size_t step) {
  ASSERT_EQ(actual.size(), expected.size()) << "step " << step;
  for (std::size_t i = 0; i < actual.size(); ++i) {
    // Priority stamps are implementation-defined; everything else must match.
    EXPECT_EQ(actual[i].id, expected[i].id) << "step " << step << " pos " << i;
    EXPECT_EQ(actual[i].price, expected[i].price) << "step " << step << " pos " << i;
    EXPECT_EQ(actual[i].remaining, expected[i].remaining) << "step " << step << " pos " << i;
    EXPECT_EQ(actual[i].account, expected[i].account) << "step " << step << " pos " << i;
  }
}

using DifferentialParam = std::tuple<std::uint64_t, SelfTradePrevention>;

class Differential : public ::testing::TestWithParam<DifferentialParam> {
 protected:
  [[nodiscard]] std::uint64_t seed() const { return std::get<0>(GetParam()); }
  [[nodiscard]] SelfTradePrevention stp() const { return std::get<1>(GetParam()); }
  [[nodiscard]] EngineConfig config() const { return EngineConfig{stp()}; }
};

TEST_P(Differential, EngineMatchesReferenceModel) {
  constexpr std::size_t kSteps = 3000;
  RecordingSink sink;
  MatchingEngine engine{config(), &sink};
  ReferenceModel model{stp()};
  CommandGenerator gen{seed()};
  std::size_t peak_orders = 0;

  for (std::size_t step = 0; step < kSteps; ++step) {
    const Command cmd = gen.next(model.live_ids());
    SCOPED_TRACE(journal::format_command(cmd));

    sink.clear();
    const auto actual = engine.execute(cmd);
    const ModelResult expected = std::visit(
        [&](const auto& c) {
          using T = std::decay_t<decltype(c)>;
          if constexpr (std::is_same_v<T, NewOrder>)
            return model.submit(c);
          else if constexpr (std::is_same_v<T, CancelOrder>)
            return model.cancel(c);
          else
            return model.replace(c);
        },
        cmd);

    ASSERT_EQ(actual.has_value(), !expected.error.has_value()) << "step " << step;
    if (!actual) {
      ASSERT_EQ(actual.error().code, *expected.error) << "step " << step;
    }
    ASSERT_EQ(sink.of_type<Trade>(), expected.trades) << "step " << step;

    const auto valid = engine.book().validate();
    ASSERT_TRUE(valid) << "step " << step << ": " << valid.error().describe();
    expect_same_orders(engine_side(engine.book(), Side::kBuy), model.side(Side::kBuy), step);
    expect_same_orders(engine_side(engine.book(), Side::kSell), model.side(Side::kSell), step);
    if (HasFatalFailure() || HasNonfatalFailure()) return;  // first divergence is enough
    peak_orders = std::max(peak_orders, engine.book().order_count());
  }

  // Guard against a degenerate generator silently weakening the test.
  const EngineStats& stats = engine.stats();
  EXPECT_GT(stats.trades, kSteps / 10);
  EXPECT_GT(stats.rejects, kSteps / 50);
  EXPECT_GT(peak_orders, 5U);
  RecordProperty("trades", static_cast<int>(stats.trades));
  RecordProperty("rejects", static_cast<int>(stats.rejects));
}

TEST_P(Differential, ExecutionReportsConserveQuantity) {
  MatchingEngine engine{config()};
  ReferenceModel model{stp()};
  CommandGenerator gen{seed() ^ 0xA5A5A5A5ULL};
  for (std::size_t step = 0; step < 2000; ++step) {
    const Command cmd = gen.next(model.live_ids());
    if (const auto* o = std::get_if<NewOrder>(&cmd)) {
      (void)model.submit(*o);
      const auto report = engine.submit(*o);
      if (!report) continue;
      const Quantity resting = report->resting;
      EXPECT_LE(report->filled + resting, o->quantity);
      if (o->time_in_force == TimeInForce::kFillOrKill) {
        EXPECT_EQ(report->status, OrderStatus::kFilled)
            << "an accepted FOK must fill completely: " << journal::format_command(cmd);
      }
      switch (report->status) {
        case OrderStatus::kFilled:
          EXPECT_EQ(report->filled, o->quantity);
          break;
        case OrderStatus::kResting:
          EXPECT_EQ(resting, o->quantity);
          break;
        case OrderStatus::kPartiallyFilled:
          EXPECT_EQ(report->filled + resting, o->quantity);
          EXPECT_GT(report->filled, kZeroQuantity);
          break;
        case OrderStatus::kCancelled:
          EXPECT_EQ(resting, kZeroQuantity);
          EXPECT_LT(report->filled, o->quantity);
          break;
      }
    } else if (const auto* c = std::get_if<CancelOrder>(&cmd)) {
      (void)model.cancel(*c);
      (void)engine.cancel(*c);
    } else {
      const auto& r = std::get<ReplaceOrder>(cmd);
      (void)model.replace(r);
      (void)engine.replace(r);
    }
  }
}

TEST_P(Differential, ReplayOfRecordedJournalIsBitIdentical) {
  std::stringstream journal_text;
  journal::JournalWriter writer{journal_text};
  RecordingSink live_events;
  MatchingEngine live{config(), &live_events};
  ReferenceModel ids{stp()};  // only used to target live ids realistically
  CommandGenerator gen{seed() + 17};

  for (std::size_t step = 0; step < 1500; ++step) {
    const Command cmd = gen.next(ids.live_ids());
    ASSERT_TRUE(writer.append(cmd));
    (void)live.execute(cmd);
    std::visit(
        [&](const auto& c) {
          using T = std::decay_t<decltype(c)>;
          if constexpr (std::is_same_v<T, NewOrder>)
            (void)ids.submit(c);
          else if constexpr (std::is_same_v<T, CancelOrder>)
            (void)ids.cancel(c);
          else
            (void)ids.replace(c);
        },
        cmd);
  }

  RecordingSink replay_events;
  MatchingEngine replayed{config(), &replay_events};
  const auto summary = journal::replay(journal_text, replayed);
  ASSERT_TRUE(summary) << summary.error().describe();
  EXPECT_EQ(summary->commands, 1500U);
  EXPECT_EQ(replay_events.events(), live_events.events());
  EXPECT_EQ(replayed.book().state_hash(), live.book().state_hash());
  EXPECT_EQ(replayed.stats(), live.stats());
}

INSTANTIATE_TEST_SUITE_P(Seeds, Differential,
                         ::testing::Combine(::testing::Values(1ULL, 2ULL, 3ULL, 42ULL, 1337ULL,
                                                              20261030ULL, 0xDEADBEEFULL,
                                                              0xFFFFFFFFFFFFFFFFULL),
                                            ::testing::Values(SelfTradePrevention::kNone,
                                                              SelfTradePrevention::kCancelResting,
                                                              SelfTradePrevention::kCancelAggressor,
                                                              SelfTradePrevention::kCancelBoth)),
                         [](const ::testing::TestParamInfo<DifferentialParam>& param_info) {
                           std::string mode{to_string(std::get<1>(param_info.param))};
                           std::replace(mode.begin(), mode.end(), '-', '_');
                           return "seed" + std::to_string(std::get<0>(param_info.param)) + "_" +
                                  mode;
                         });

}  // namespace
}  // namespace lobster
