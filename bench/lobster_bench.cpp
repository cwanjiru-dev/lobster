// lobster-bench: single-threaded throughput and latency of the matching engine.
//
//   lobster-bench [--commands N] [--seed S] [--stp MODE] [--reserve N]
//
// The workload is generated up front (so generation cost is not measured)
// and resembles a busy continuous session: ~55% new limit orders clustered
// around a slowly drifting mid, ~10% marketable IOC/market orders, ~25%
// cancels and ~10% replaces of live orders. The final state hash is printed
// so that runs on different machines can be checked for determinism.
//
// Build in Release for meaningful numbers.

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "lobster/engine/matching_engine.hpp"

namespace {

using Clock = std::chrono::steady_clock;

class SplitMix64 {
 public:
  explicit SplitMix64(std::uint64_t seed) noexcept : state_(seed) {}
  std::uint64_t next() noexcept {
    std::uint64_t z = (state_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31U);
  }
  std::int64_t between(std::int64_t lo, std::int64_t hi) noexcept {
    return lo + static_cast<std::int64_t>(next() % (static_cast<std::uint64_t>(hi - lo) + 1U));
  }

 private:
  std::uint64_t state_;
};

struct Options {
  std::size_t commands = 2'000'000;
  std::uint64_t seed = 1;
  lobster::SelfTradePrevention stp = lobster::SelfTradePrevention::kNone;
  std::size_t reserve = 0;
};

template <typename T>
bool parse_int(std::string_view text, T& out) {
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && ptr == text.data() + text.size();
}

std::optional<Options> parse_args(std::span<char*> args) {
  Options opts;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string_view arg{args[i]};
    const bool has_value = i + 1 < args.size();
    const bool numeric_ok =
        has_value && ((arg == "--commands" && parse_int(args[i + 1], opts.commands)) ||
                      (arg == "--seed" && parse_int(args[i + 1], opts.seed)) ||
                      (arg == "--reserve" && parse_int(args[i + 1], opts.reserve)));
    if (numeric_ok) {
      ++i;
    } else if (arg == "--stp" && has_value) {
      const std::string_view mode{args[++i]};
      using lobster::SelfTradePrevention;
      bool matched = false;
      for (const auto m :
           {SelfTradePrevention::kNone, SelfTradePrevention::kCancelResting,
            SelfTradePrevention::kCancelAggressor, SelfTradePrevention::kCancelBoth}) {
        if (mode == lobster::to_string(m)) {
          opts.stp = m;
          matched = true;
        }
      }
      if (!matched) return std::nullopt;
    } else {
      return std::nullopt;
    }
  }
  return opts;
}

std::vector<lobster::Command> make_workload(const Options& opts) {
  using namespace lobster;
  SplitMix64 rng{opts.seed};
  std::vector<Command> out;
  out.reserve(opts.commands);
  std::vector<OrderId> live;  // approximate: may contain filled ids, like real flow
  std::uint64_t next_id = 0;
  std::int64_t mid = 100'000;

  for (std::size_t i = 0; i < opts.commands; ++i) {
    if (i % 1000 == 0) mid = std::clamp<std::int64_t>(mid + rng.between(-5, 5), 1'000, 1'000'000);
    const auto roll = rng.between(1, 100);
    if (roll <= 65 || live.size() < 100) {
      NewOrder o;
      o.id = OrderId{++next_id};
      o.account = AccountId{static_cast<std::uint32_t>(rng.between(1, 64))};
      o.side = rng.between(0, 1) == 0 ? Side::kBuy : Side::kSell;
      o.quantity = Quantity{rng.between(1, 500)};
      const std::int64_t sign = o.side == Side::kBuy ? -1 : 1;
      if (roll <= 55 || live.size() < 100) {
        o.price = Price{mid + sign * rng.between(1, 50)};  // passive
        live.push_back(o.id);
      } else if (roll <= 62) {
        o.price = Price{mid - sign * rng.between(0, 10)};  // marketable limit
        o.time_in_force = TimeInForce::kImmediateOrCancel;
      } else {
        o.type = OrderType::kMarket;
        o.time_in_force = TimeInForce::kImmediateOrCancel;
      }
      out.emplace_back(o);
    } else {
      const auto idx = static_cast<std::size_t>(rng.between(0, std::ssize(live) - 1));
      const OrderId target = live[idx];
      if (roll <= 90) {
        out.emplace_back(CancelOrder{target});
        live[idx] = live.back();
        live.pop_back();
      } else {
        out.emplace_back(
            ReplaceOrder{target, Price{mid + rng.between(-50, 50)}, Quantity{rng.between(1, 500)}});
      }
    }
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  const auto opts = parse_args(std::span<char*>{argv, static_cast<std::size_t>(argc)});
  if (!opts) {
    std::cerr << "usage: lobster-bench [--commands N] [--seed S] [--stp MODE] [--reserve N]\n";
    return 2;
  }

  const auto workload = make_workload(*opts);
  lobster::MatchingEngine engine{lobster::EngineConfig{opts->stp, opts->reserve}};
  std::vector<std::int64_t> latencies_ns;
  latencies_ns.reserve(workload.size());

  const auto start = Clock::now();
  for (const auto& command : workload) {
    const auto t0 = Clock::now();
    (void)engine.execute(command);
    latencies_ns.push_back(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
  }
  const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();

  std::sort(latencies_ns.begin(), latencies_ns.end());
  const auto pct = [&](double p) {
    if (latencies_ns.empty()) return std::int64_t{0};
    const auto idx = static_cast<std::size_t>(p * static_cast<double>(latencies_ns.size() - 1));
    return latencies_ns[idx];
  };

  const auto& stats = engine.stats();
  std::cout << "commands      " << workload.size() << "\n"
            << "elapsed       " << std::fixed << std::setprecision(3) << elapsed << " s\n"
            << "throughput    " << std::setprecision(2)
            << static_cast<double>(workload.size()) / elapsed / 1e6 << " M cmd/s\n"
            << "latency (ns)  p50=" << pct(0.50) << " p90=" << pct(0.90) << " p99=" << pct(0.99)
            << " p99.9=" << pct(0.999) << " max=" << pct(1.0) << "\n"
            << "trades        " << stats.trades << "\n"
            << "rejects       " << stats.rejects << "\n"
            << "resting       " << engine.book().order_count() << " orders, "
            << engine.book().level_count(lobster::Side::kBuy) << "/"
            << engine.book().level_count(lobster::Side::kSell) << " bid/ask levels\n"
            << "state_hash    " << std::hex << std::setw(16) << std::setfill('0')
            << engine.book().state_hash() << "\n";
  return 0;
}
