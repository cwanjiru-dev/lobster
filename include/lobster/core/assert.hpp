#pragma once

/// \file assert.hpp
/// Always-on contract checks.
///
/// LOBSTER_ASSERT guards preconditions whose violation indicates a bug in the
/// caller or in lobster itself (never a bad input; inputs are validated and
/// reported through Expected). The checks stay enabled in Release builds:
/// continuing with a corrupted book is far worse than a crash, and each check
/// is a single predictable branch.

#include <source_location>

namespace lobster::detail {

[[noreturn]] void assertion_failed(const char* expression, const char* message,
                                   std::source_location where) noexcept;

}  // namespace lobster::detail

#define LOBSTER_ASSERT(expr, msg)                                              \
  do {                                                                         \
    if (!(expr)) [[unlikely]] {                                                \
      ::lobster::detail::assertion_failed(#expr, (msg),                        \
                                          std::source_location::current());    \
    }                                                                          \
  } while (false)
