#include <cstdlib>

#include "lobster/engine/matching_engine.hpp"
#include "lobster/journal/codec.hpp"

int main() {
  lobster::MatchingEngine engine;
  const auto cmd = lobster::journal::parse_command("NEW 1 1 BUY LIMIT 100 5 GTC");
  if (!cmd || !*cmd || !engine.execute(**cmd)) return EXIT_FAILURE;
  return engine.book().order_count() == 1 ? EXIT_SUCCESS : EXIT_FAILURE;
}
