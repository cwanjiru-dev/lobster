// Minimal example of embedding lobster in an application.
//
// Build: part of the default build when LOBSTER_BUILD_TOOLS=ON
//        (target `lobster-example-embed`).

#include <iostream>

#include "lobster/engine/matching_engine.hpp"
#include "lobster/journal/codec.hpp"

namespace {

/// Application-side sink: forward trades to a (pretend) market-data feed.
class TradePublisher final : public lobster::EventSink {
 public:
  void on_event(const lobster::Event& event) override {
    if (const auto* trade = std::get_if<lobster::Trade>(&event.body)) {
      std::cout << "publish: " << lobster::journal::format_event(event) << "  (notional "
                << trade->price.value() * trade->quantity.value() << ")\n";
    }
  }
};

}  // namespace

int main() {
  using namespace lobster;

  TradePublisher publisher;
  MatchingEngine engine{EngineConfig{}, &publisher};

  NewOrder ask;
  ask.id = OrderId{1};
  ask.account = AccountId{10};
  ask.side = Side::kSell;
  ask.price = Price{10'000};
  ask.quantity = Quantity{50};
  if (auto report = engine.submit(ask); !report) {
    std::cerr << "unexpected reject: " << report.error().describe() << "\n";
    return 1;
  }

  NewOrder bid = ask;
  bid.id = OrderId{2};
  bid.account = AccountId{20};
  bid.side = Side::kBuy;
  bid.price = Price{10'010};
  bid.quantity = Quantity{80};

  const auto report = engine.submit(bid);
  if (!report) {
    std::cerr << "unexpected reject: " << report.error().describe() << "\n";
    return 1;
  }
  std::cout << "order " << report->id.value() << ": " << to_string(report->status)
            << ", filled " << report->filled.value() << ", resting " << report->resting.value()
            << "\n";

  // Errors are values: a duplicate id is reported, not thrown.
  const auto dup = engine.submit(bid);
  std::cout << "resubmit: " << (dup ? "accepted" : dup.error().describe()) << "\n";
  return 0;
}
