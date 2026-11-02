#include "lobster/journal/codec.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <system_error>

namespace lobster::journal {
namespace {

constexpr bool is_space(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

/// Whitespace tokenizer with a fixed upper bound; no allocation.
class Tokens {
 public:
  static constexpr std::size_t kMax = 10;

  explicit Tokens(std::string_view line) noexcept {
    std::size_t i = 0;
    while (i < line.size()) {
      while (i < line.size() && is_space(line[i])) ++i;
      if (i == line.size()) break;
      const std::size_t start = i;
      while (i < line.size() && !is_space(line[i])) ++i;
      if (count_ == kMax) {
        overflow_ = true;
        return;
      }
      tokens_[count_++] = line.substr(start, i - start);
    }
  }

  [[nodiscard]] std::size_t size() const noexcept { return count_; }
  [[nodiscard]] bool overflow() const noexcept { return overflow_; }
  [[nodiscard]] std::string_view operator[](std::size_t i) const noexcept { return tokens_[i]; }

 private:
  std::array<std::string_view, kMax> tokens_{};
  std::size_t count_{};
  bool overflow_{};
};

Unexpected<Error> parse_error(std::string message) {
  return fail(ErrorCode::kParseError, std::move(message));
}

template <typename Strong>
Expected<Strong> parse_number(std::string_view token, std::string_view field) {
  using Rep = typename Strong::rep_type;
  Rep value{};
  const char* first = token.data();
  const char* last = token.data() + token.size();
  const auto [ptr, ec] = std::from_chars(first, last, value);
  if (ec == std::errc::result_out_of_range) {
    return parse_error(std::string{field} + " out of range: '" + std::string{token} + "'");
  }
  if (ec != std::errc{} || ptr != last) {
    return parse_error("invalid " + std::string{field} + ": '" + std::string{token} + "'");
  }
  return Strong{value};
}

Expected<Side> parse_side(std::string_view token) {
  if (token == "BUY") return Side::kBuy;
  if (token == "SELL") return Side::kSell;
  return parse_error("invalid side: '" + std::string{token} + "'");
}

Expected<OrderType> parse_type(std::string_view token) {
  if (token == "LIMIT") return OrderType::kLimit;
  if (token == "MARKET") return OrderType::kMarket;
  return parse_error("invalid order type: '" + std::string{token} + "'");
}

Expected<TimeInForce> parse_tif(std::string_view token) {
  if (token == "GTC") return TimeInForce::kGoodTillCancel;
  if (token == "IOC") return TimeInForce::kImmediateOrCancel;
  if (token == "FOK") return TimeInForce::kFillOrKill;
  return parse_error("invalid time in force: '" + std::string{token} + "'");
}

Unexpected<Error> arity_error(std::string_view verb, std::string_view expected) {
  return parse_error(std::string{verb} + " expects " + std::string{expected});
}

/// Collects the first error while fields are decoded, so each field reads
/// as a single line and the first failing token is the one reported.
class FieldReader {
 public:
  template <typename T>
  T take(Expected<T> parsed) {
    if (parsed) return *std::move(parsed);
    if (!error_) error_ = std::move(parsed).error();
    return T{};
  }
  [[nodiscard]] const std::optional<Error>& error() const noexcept { return error_; }

 private:
  std::optional<Error> error_;
};

Expected<std::optional<Command>> parse_new(const Tokens& t) {
  if (t.size() != 8 && t.size() != 9) {
    return arity_error("NEW", "<id> <account> <side> <type> <price> <qty> <tif> [POST_ONLY]");
  }
  FieldReader r;
  NewOrder o;
  o.id = r.take(parse_number<OrderId>(t[1], "order id"));
  o.account = r.take(parse_number<AccountId>(t[2], "account"));
  o.side = r.take(parse_side(t[3]));
  o.type = r.take(parse_type(t[4]));
  o.price = r.take(parse_number<Price>(t[5], "price"));
  o.quantity = r.take(parse_number<Quantity>(t[6], "quantity"));
  o.time_in_force = r.take(parse_tif(t[7]));
  if (const auto& error = r.error()) return Unexpected<Error>{*error};
  if (t.size() == 9) {
    if (t[8] != "POST_ONLY") return parse_error("unexpected token: '" + std::string{t[8]} + "'");
    o.post_only = true;
  }
  if (o.type == OrderType::kMarket && o.price != Price{0}) {
    return parse_error("MARKET orders must have price 0");
  }
  return std::optional<Command>{o};
}

Expected<std::optional<Command>> parse_cancel(const Tokens& t) {
  if (t.size() != 2) return arity_error("CANCEL", "<id>");
  FieldReader r;
  CancelOrder c;
  c.id = r.take(parse_number<OrderId>(t[1], "order id"));
  if (const auto& error = r.error()) return Unexpected<Error>{*error};
  return std::optional<Command>{c};
}

Expected<std::optional<Command>> parse_replace(const Tokens& t) {
  if (t.size() != 4) return arity_error("REPLACE", "<id> <price> <qty>");
  FieldReader r;
  ReplaceOrder c;
  c.id = r.take(parse_number<OrderId>(t[1], "order id"));
  c.price = r.take(parse_number<Price>(t[2], "price"));
  c.quantity = r.take(parse_number<Quantity>(t[3], "quantity"));
  if (const auto& error = r.error()) return Unexpected<Error>{*error};
  return std::optional<Command>{c};
}

void append(std::string& out, std::string_view s) {
  out.append(s);
}

template <typename Strong>
void append_number(std::string& out, Strong value) {
  std::array<char, 24> buf{};
  const auto [ptr, ec] = std::to_chars(buf.data(), buf.data() + buf.size(), value.value());
  (void)ec;  // 24 chars always suffice for 64-bit integers
  out.append(buf.data(), ptr);
}

template <typename... Parts>
std::string join(const Parts&... parts) {
  std::string out;
  bool first = true;
  auto put = [&](const auto& part) {
    if (!first) out.push_back(' ');
    first = false;
    using P = std::decay_t<decltype(part)>;
    if constexpr (std::is_convertible_v<P, std::string_view>) {
      append(out, part);
    } else {
      append_number(out, part);
    }
  };
  (put(parts), ...);
  return out;
}

}  // namespace

Expected<std::optional<Command>> parse_command(std::string_view line) {
  // Comments are free text: detect them before tokenizing so that their
  // length is unconstrained.
  const auto* const first = std::find_if_not(line.begin(), line.end(), is_space);
  if (first == line.end() || *first == '#') return std::optional<Command>{};

  const Tokens t{line};
  if (t.overflow()) return parse_error("too many tokens");

  const std::string_view verb = t[0];
  if (verb == "NEW") return parse_new(t);
  if (verb == "CANCEL") return parse_cancel(t);
  if (verb == "REPLACE") return parse_replace(t);
  return parse_error("unknown command: '" + std::string{verb} + "'");
}

std::string format_command(const Command& command) {
  return std::visit(
      [](const auto& c) -> std::string {
        using T = std::decay_t<decltype(c)>;
        if constexpr (std::is_same_v<T, NewOrder>) {
          const Price price = c.type == OrderType::kMarket ? Price{0} : c.price;
          std::string line = join(std::string_view{"NEW"}, c.id, c.account, to_string(c.side),
                                  to_string(c.type), price, c.quantity, to_string(c.time_in_force));
          if (c.post_only) line += " POST_ONLY";
          return line;
        } else if constexpr (std::is_same_v<T, CancelOrder>) {
          return join(std::string_view{"CANCEL"}, c.id);
        } else {
          return join(std::string_view{"REPLACE"}, c.id, c.price, c.quantity);
        }
      },
      command);
}

std::string format_event(const Event& event) {
  return std::visit(
      [&](const auto& e) -> std::string {
        using T = std::decay_t<decltype(e)>;
        const SequenceNumber seq = event.sequence;
        if constexpr (std::is_same_v<T, OrderAccepted>) {
          return join(seq, std::string_view{"ACCEPTED"}, e.id, to_string(e.side), e.price,
                      e.quantity);
        } else if constexpr (std::is_same_v<T, OrderRejected>) {
          return join(seq, std::string_view{"REJECTED"}, e.id, to_string(e.reason));
        } else if constexpr (std::is_same_v<T, Trade>) {
          return join(seq, std::string_view{"TRADE"}, e.aggressor, e.resting,
                      to_string(e.aggressor_side), e.price, e.quantity);
        } else if constexpr (std::is_same_v<T, OrderRested>) {
          return join(seq, std::string_view{"RESTED"}, e.id, to_string(e.side), e.price,
                      e.quantity);
        } else if constexpr (std::is_same_v<T, OrderCancelled>) {
          return join(seq, std::string_view{"CANCELLED"}, e.id, e.quantity, to_string(e.reason));
        } else {
          return join(seq, std::string_view{"REPLACED"}, e.id, e.price, e.quantity,
                      std::string_view{e.priority_retained ? "KEPT" : "LOST"});
        }
      },
      event.body);
}

}  // namespace lobster::journal
