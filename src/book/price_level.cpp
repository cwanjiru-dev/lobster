#include "lobster/book/price_level.hpp"

#include "lobster/core/assert.hpp"

namespace lobster {

RestingOrder& PriceLevel::front() noexcept {
  LOBSTER_ASSERT(!orders_.empty(), "front() on empty price level");
  return orders_.front();
}

const RestingOrder& PriceLevel::front() const noexcept {
  LOBSTER_ASSERT(!orders_.empty(), "front() on empty price level");
  return orders_.front();
}

PriceLevel::iterator PriceLevel::push_back(const RestingOrder& order) {
  LOBSTER_ASSERT(order.price == price_, "order price does not match level");
  orders_.push_back(order);
  total_ += order.remaining;
  return std::prev(orders_.end());
}

void PriceLevel::reduce(iterator it, Quantity delta) noexcept {
  LOBSTER_ASSERT(delta > kZeroQuantity && delta <= it->remaining, "reduce out of range");
  it->remaining -= delta;
  total_ -= delta;
}

void PriceLevel::erase(iterator it) noexcept {
  total_ -= it->remaining;
  orders_.erase(it);
}

}  // namespace lobster
