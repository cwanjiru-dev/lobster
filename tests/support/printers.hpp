#pragma once

// GoogleTest value printers for lobster vocabulary types, found via ADL.
// Without these, failures print strong types as raw byte dumps.

#include <ostream>

#include "lobster/core/error.hpp"
#include "lobster/core/types.hpp"
#include "lobster/engine/matching_engine.hpp"

namespace lobster {

template <typename Tag, typename Rep, bool Arithmetic>
void PrintTo(StrongInt<Tag, Rep, Arithmetic> value, std::ostream* os) {
  *os << value.value();
}

inline void PrintTo(ErrorCode code, std::ostream* os) {
  *os << to_string(code);
}
inline void PrintTo(OrderStatus status, std::ostream* os) {
  *os << to_string(status);
}
inline void PrintTo(SelfTradePrevention mode, std::ostream* os) {
  *os << to_string(mode);
}
inline void PrintTo(Side side, std::ostream* os) {
  *os << to_string(side);
}

}  // namespace lobster
