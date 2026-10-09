#include "lobster/book/order_book.hpp"

#include <algorithm>
#include <string>

#include "lobster/core/assert.hpp"

namespace lobster {
namespace {

class Fnv1a64 {
 public:
  template <typename T>
    requires std::is_integral_v<T>
  void mix(T value) noexcept {
    auto bits = static_cast<std::uint64_t>(value);
    for (std::size_t i = 0; i < sizeof(T); ++i) {
      hash_ ^= bits & 0xFFU;
      hash_ *= kPrime;
      bits >>= 8U;
    }
  }
  [[nodiscard]] std::uint64_t digest() const noexcept { return hash_; }

 private:
  static constexpr std::uint64_t kOffset = 0xcbf29ce484222325ULL;
  static constexpr std::uint64_t kPrime = 0x100000001b3ULL;
  std::uint64_t hash_ = kOffset;
};

std::string describe_order(const RestingOrder& o) {
  return "order " + std::to_string(o.id.value()) + " @" + std::to_string(o.price.value());
}

}  // namespace

Expected<void> OrderBook::add(const RestingOrder& order) {
  if (!is_valid_price(order.price)) return fail(ErrorCode::kInvalidPrice);
  if (!is_valid_quantity(order.remaining)) return fail(ErrorCode::kInvalidQuantity);
  if (index_.contains(order.id)) {
    return fail(ErrorCode::kDuplicateOrderId, std::to_string(order.id.value()));
  }

  // Reserve the index slot first so that, if the level insert throws, we
  // can roll back without leaving a dangling queue entry (strong guarantee).
  auto [slot, inserted] = index_.try_emplace(order.id, Locator{nullptr, {}});
  LOBSTER_ASSERT(inserted, "index slot unexpectedly occupied");
  try {
    visit_side(order.side, [&](auto& levels) {
      auto [level_it, created] = levels.try_emplace(order.price, order.price);
      try {
        slot->second = Locator{&level_it->second, level_it->second.push_back(order)};
      } catch (...) {
        if (created) levels.erase(level_it);
        throw;
      }
    });
  } catch (...) {
    index_.erase(slot);
    throw;
  }
  return {};
}

Expected<RestingOrder> OrderBook::remove(OrderId id) {
  const auto found = index_.find(id);
  if (found == index_.end()) {
    return fail(ErrorCode::kUnknownOrderId, std::to_string(id.value()));
  }
  const Locator loc = found->second;
  RestingOrder removed = *loc.position;
  index_.erase(found);
  loc.level->erase(loc.position);
  erase_level_if_empty(*loc.level);
  return removed;
}

Expected<void> OrderBook::reduce_to(OrderId id, Quantity new_remaining) {
  const auto found = index_.find(id);
  if (found == index_.end()) {
    return fail(ErrorCode::kUnknownOrderId, std::to_string(id.value()));
  }
  const Locator& loc = found->second;
  if (new_remaining <= kZeroQuantity || new_remaining > loc.position->remaining) {
    return fail(ErrorCode::kInvalidQuantity, "reduce_to must not increase quantity");
  }
  const Quantity delta = loc.position->remaining - new_remaining;
  if (delta > kZeroQuantity) loc.level->reduce(loc.position, delta);
  return {};
}

RestingOrder OrderBook::fill_best(Side side, Quantity qty) noexcept {
  return visit_side(side, [&](auto& levels) {
    LOBSTER_ASSERT(!levels.empty(), "fill_best on empty side");
    const auto level_it = levels.begin();
    PriceLevel& level = level_it->second;
    RestingOrder& front = level.front();
    LOBSTER_ASSERT(qty > kZeroQuantity && qty <= front.remaining, "fill quantity out of range");

    const auto found = index_.find(front.id);
    LOBSTER_ASSERT(found != index_.end(), "best order missing from index");
    const PriceLevel::iterator position = found->second.position;
    level.reduce(position, qty);
    RestingOrder after = *position;
    if (after.remaining == kZeroQuantity) {
      index_.erase(found);
      level.erase(position);
      if (level.empty()) levels.erase(level_it);
    }
    return after;
  });
}

const RestingOrder* OrderBook::find(OrderId id) const noexcept {
  const auto found = index_.find(id);
  return found == index_.end() ? nullptr : &*found->second.position;
}

const RestingOrder* OrderBook::best(Side side) const noexcept {
  return visit_side(side, [](const auto& levels) -> const RestingOrder* {
    return levels.empty() ? nullptr : &levels.begin()->second.front();
  });
}

std::optional<Price> OrderBook::best_price(Side side) const noexcept {
  return visit_side(side, [](const auto& levels) -> std::optional<Price> {
    if (levels.empty()) return std::nullopt;
    return levels.begin()->first;
  });
}

Quantity OrderBook::executable_quantity(Side aggressor_side, std::optional<Price> limit,
                                        Quantity cap) const noexcept {
  return visit_side(opposite(aggressor_side), [&](const auto& levels) {
    Quantity available{};
    for (const auto& [price, level] : levels) {
      if (limit && !crosses(aggressor_side, *limit, price)) break;
      available += level.total_quantity();
      if (available >= cap) return cap;
    }
    return available;
  });
}

std::vector<LevelSummary> OrderBook::depth(Side side, std::size_t max_levels) const {
  std::vector<LevelSummary> out;
  visit_side(side, [&](const auto& levels) {
    out.reserve(std::min(max_levels, levels.size()));
    for (const auto& [price, level] : levels) {
      if (out.size() == max_levels) break;
      out.push_back(LevelSummary{price, level.total_quantity(), level.order_count()});
    }
  });
  return out;
}

std::size_t OrderBook::level_count(Side side) const noexcept {
  return visit_side(side, [](const auto& levels) { return levels.size(); });
}

std::uint64_t OrderBook::state_hash() const noexcept {
  Fnv1a64 h;
  for (const Side side : {Side::kBuy, Side::kSell}) {
    h.mix(static_cast<std::uint8_t>(side));
    visit_side(side, [&](const auto& levels) {
      h.mix(levels.size());
      for (const auto& [price, level] : levels) {
        h.mix(price.value());
        h.mix(level.order_count());
        for (const RestingOrder& o : level.orders()) {
          h.mix(o.id.value());
          h.mix(o.account.value());
          h.mix(o.remaining.value());
        }
      }
    });
  }
  return h.digest();
}

Expected<void> OrderBook::validate() const {
  std::size_t seen = 0;
  std::string problem;

  auto check_side = [&](Side side, const auto& levels) {
    for (const auto& [price, level] : levels) {
      if (level.empty()) {
        problem = "empty level at " + std::to_string(price.value());
        return false;
      }
      if (level.price() != price) {
        problem = "level key/price mismatch at " + std::to_string(price.value());
        return false;
      }
      Quantity sum{};
      for (auto it = level.orders().begin(); it != level.orders().end(); ++it) {
        const RestingOrder& o = *it;
        if (o.side != side || o.price != price) {
          problem = describe_order(o) + " filed under wrong side/price";
          return false;
        }
        if (!is_valid_quantity(o.remaining)) {
          problem = describe_order(o) + " has non-positive remaining";
          return false;
        }
        const auto found = index_.find(o.id);
        if (found == index_.end() || &*found->second.position != &o ||
            found->second.level != &level) {
          problem = describe_order(o) + " missing from or stale in index";
          return false;
        }
        sum += o.remaining;
        ++seen;
      }
      if (sum != level.total_quantity()) {
        problem = "level total out of sync at " + std::to_string(price.value());
        return false;
      }
    }
    return true;
  };

  if (!check_side(Side::kBuy, bids_) || !check_side(Side::kSell, asks_)) {
    return fail(ErrorCode::kInvariantViolation, problem);
  }
  if (seen != index_.size()) {
    return fail(ErrorCode::kInvariantViolation, "index contains orders not on the book");
  }
  const auto bid = best_price(Side::kBuy);
  const auto ask = best_price(Side::kSell);
  if (bid && ask && *bid >= *ask) {
    return fail(ErrorCode::kInvariantViolation, "book is crossed");
  }
  return {};
}

void OrderBook::erase_level_if_empty(const PriceLevel& level) {
  if (!level.empty()) return;
  // A level object belongs to exactly one side; find it by key and confirm
  // identity so a bid and an ask at the same price can never be confused.
  const Price price = level.price();
  if (const auto it = bids_.find(price); it != bids_.end() && &it->second == &level) {
    bids_.erase(it);
  } else if (const auto jt = asks_.find(price); jt != asks_.end() && &jt->second == &level) {
    asks_.erase(jt);
  } else {
    LOBSTER_ASSERT(false, "level not owned by this book");
  }
}

}  // namespace lobster
