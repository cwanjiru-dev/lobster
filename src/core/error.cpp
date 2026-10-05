#include "lobster/core/error.hpp"

#include <cstdio>
#include <cstdlib>

#include "lobster/core/assert.hpp"

namespace lobster {

std::string_view to_string(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::kInvalidPrice:
      return "invalid_price";
    case ErrorCode::kInvalidQuantity:
      return "invalid_quantity";
    case ErrorCode::kInvalidOrder:
      return "invalid_order";
    case ErrorCode::kDuplicateOrderId:
      return "duplicate_order_id";
    case ErrorCode::kUnknownOrderId:
      return "unknown_order_id";
    case ErrorCode::kWouldCross:
      return "would_cross";
    case ErrorCode::kInsufficientLiquidity:
      return "insufficient_liquidity";
    case ErrorCode::kNoLiquidity:
      return "no_liquidity";
    case ErrorCode::kParseError:
      return "parse_error";
    case ErrorCode::kIoError:
      return "io_error";
    case ErrorCode::kInvariantViolation:
      return "invariant_violation";
  }
  return "unknown_error";
}

std::string Error::describe() const {
  std::string out{to_string(code)};
  if (!message.empty()) {
    out += ": ";
    out += message;
  }
  return out;
}

namespace detail {

void assertion_failed(const char* expression, const char* message,
                      std::source_location where) noexcept {
  std::fprintf(stderr, "lobster: assertion failed: %s (%s)\n  at %s:%u in %s\n", expression,
               message, where.file_name(), static_cast<unsigned>(where.line()),
               where.function_name());
  std::fflush(stderr);
  std::abort();
}

}  // namespace detail
}  // namespace lobster
