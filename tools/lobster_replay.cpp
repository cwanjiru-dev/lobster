// lobster-replay: replay a command journal and report the resulting book.
//
//   lobster-replay [--quiet] [--depth N] [--stp MODE] <journal | ->
//
// Exit status: 0 on success, 1 on malformed input or I/O failure, 2 on bad
// usage. Engine rejections are normal and do not affect the exit status.

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "lobster/engine/matching_engine.hpp"
#include "lobster/journal/journal.hpp"

namespace {

constexpr int kExitOk = 0;
constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;

struct Options {
  bool quiet = false;
  std::size_t depth = 5;
  lobster::SelfTradePrevention stp = lobster::SelfTradePrevention::kNone;
  std::string path;
};

void print_usage(std::ostream& out) {
  out << "usage: lobster-replay [--quiet] [--depth N] [--stp MODE] <journal | ->\n"
         "\n"
         "Replays a lobster command journal through a fresh matching engine,\n"
         "printing every event, then the final book, statistics and state hash.\n"
         "\n"
         "  -q, --quiet     do not print individual events\n"
         "  -d, --depth N   number of price levels to show per side (default 5)\n"
         "  -s, --stp MODE  self-trade prevention: none (default), cancel-resting,\n"
         "                  cancel-aggressor, cancel-both\n"
         "  -h, --help      show this help\n";
}

std::optional<lobster::SelfTradePrevention> parse_stp(std::string_view text) {
  using lobster::SelfTradePrevention;
  for (const auto mode :
       {SelfTradePrevention::kNone, SelfTradePrevention::kCancelResting,
        SelfTradePrevention::kCancelAggressor, SelfTradePrevention::kCancelBoth}) {
    if (text == lobster::to_string(mode)) return mode;
  }
  return std::nullopt;
}

bool parse_size(std::string_view text, std::size_t& out) {
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && ptr == text.data() + text.size();
}

// Returns an exit code if parsing should stop the program.
std::optional<int> parse_args(std::span<char*> args, Options& opts) {
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string_view arg{args[i]};
    if (arg == "-h" || arg == "--help") {
      print_usage(std::cout);
      return kExitOk;
    }
    if (arg == "-q" || arg == "--quiet") {
      opts.quiet = true;
    } else if (arg == "-d" || arg == "--depth") {
      if (i + 1 == args.size() || !parse_size(args[i + 1], opts.depth)) {
        std::cerr << "lobster-replay: --depth requires a non-negative integer\n";
        return kExitUsage;
      }
      ++i;
    } else if (arg == "-s" || arg == "--stp") {
      const auto mode = i + 1 < args.size() ? parse_stp(args[i + 1]) : std::nullopt;
      if (!mode) {
        std::cerr << "lobster-replay: --stp requires one of none, cancel-resting, "
                     "cancel-aggressor, cancel-both\n";
        return kExitUsage;
      }
      opts.stp = *mode;
      ++i;
    } else if (arg.starts_with('-') && arg != "-") {
      std::cerr << "lobster-replay: unknown option '" << arg << "'\n";
      return kExitUsage;
    } else if (!opts.path.empty()) {
      std::cerr << "lobster-replay: only one journal may be given\n";
      return kExitUsage;
    } else {
      opts.path = arg;
    }
  }
  if (opts.path.empty()) {
    print_usage(std::cerr);
    return kExitUsage;
  }
  return std::nullopt;
}

void print_book(const lobster::OrderBook& book, std::size_t depth) {
  using lobster::Side;
  const auto bids = book.depth(Side::kBuy, depth);
  const auto asks = book.depth(Side::kSell, depth);
  std::cout << "\n" << std::setw(24) << "BIDS" << " | " << "ASKS\n";
  std::cout << std::setw(8) << "orders" << std::setw(8) << "qty" << std::setw(8) << "price" << " | "
            << std::left << std::setw(8) << "price" << std::setw(8) << "qty" << std::setw(8)
            << "orders" << std::right << "\n";
  const std::size_t rows = std::max(bids.size(), asks.size());
  for (std::size_t i = 0; i < rows; ++i) {
    if (i < bids.size()) {
      std::cout << std::setw(8) << bids[i].order_count << std::setw(8) << bids[i].quantity.value()
                << std::setw(8) << bids[i].price.value();
    } else {
      std::cout << std::setw(24) << "";
    }
    std::cout << " | ";
    if (i < asks.size()) {
      std::cout << std::left << std::setw(8) << asks[i].price.value() << std::setw(8)
                << asks[i].quantity.value() << std::setw(8) << asks[i].order_count << std::right;
    }
    std::cout << "\n";
  }
}

}  // namespace

int main(int argc, char** argv) {
  Options opts;
  if (const auto exit_code =
          parse_args(std::span<char*>{argv, static_cast<std::size_t>(argc)}, opts)) {
    return *exit_code;
  }

  std::ifstream file;
  std::istream* in = &std::cin;
  if (opts.path != "-") {
    file.open(opts.path);
    if (!file) {
      std::cerr << "lobster-replay: cannot open '" << opts.path << "'\n";
      return kExitFailure;
    }
    in = &file;
  }

  lobster::journal::EventPrinter printer{std::cout};
  lobster::MatchingEngine engine{lobster::EngineConfig{opts.stp}, opts.quiet ? nullptr : &printer};

  const auto summary = lobster::journal::replay(*in, engine);
  if (!summary) {
    std::cerr << "lobster-replay: " << summary.error().describe() << "\n";
    return kExitFailure;
  }

  print_book(engine.book(), opts.depth);

  const auto& stats = engine.stats();
  std::cout << "\ncommands=" << summary->commands << " rejected=" << summary->rejected
            << " trades=" << stats.trades << " volume=" << stats.volume.value()
            << " resting=" << engine.book().order_count()
            << " last_seq=" << engine.last_sequence().value() << "\nstate_hash=" << std::hex
            << std::setw(16) << std::setfill('0') << engine.book().state_hash() << std::dec << "\n";
  return kExitOk;
}
