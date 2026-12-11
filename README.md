# lobster

[![CI](https://github.com/cwanjiru-dev/lobster/actions/workflows/ci.yml/badge.svg)](https://github.com/cwanjiru-dev/lobster/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)
![License: MIT](https://img.shields.io/badge/license-MIT-green.svg)

**lobster** is a deterministic limit order book and matching engine written in C++20.

Given the same configuration and the same sequence of commands, lobster produces exactly the same events (sequence numbers included) and exactly the same final book, on every platform and every run. The engine has no wall clock, no randomness and no floating point, and nothing in the matching path depends on hash-map iteration order. That guarantee is what makes the journal-and-replay workflow, the differential test suite and cross-machine benchmark comparisons possible.

```text
$ lobster-replay --depth 3 examples/opening_auction.jrnl
1 ACCEPTED 1 BUY 9950 300
2 RESTED 1 BUY 9950 300
...
13 TRADE 7 4 BUY 10025 150
14 TRADE 7 5 BUY 10025 100
15 TRADE 7 2 BUY 10050 150
16 REJECTED 8 insufficient_liquidity
17 REPLACED 1 9960 300 LOST
...
commands=13 rejected=3 trades=5 volume=600 resting=1 last_seq=24
state_hash=80ca1a59ffbd82d3
```

## Features

- **Price-time priority** matching for one instrument, with O(log L) best-level access (L = price levels) and O(1) cancel by id.
- **Order types:** limit and market.
- **Time in force:** GTC, IOC and FOK, plus **post-only**.
- **Cancel/replace** with venue-style priority rules. Reducing quantity at the same price keeps time priority. Changing the price or increasing quantity loses it, and the order is re-entered as a new aggressor.
- **Self-trade prevention:** `cancel-resting`, `cancel-aggressor` or `cancel-both`, applied per resting order in priority order. FOK pre-checks take it into account.
- **Sequenced event stream** (`Accepted`, `Rejected`, `Trade`, `Rested`, `Cancelled`, `Replaced`) for every state change, plus a synchronous `ExecutionReport` for the caller.
- **Journal and replay:** a diff-able text command format. Recording a session and replaying it reproduces the identical event stream and book hash.
- **Typed errors everywhere:** every fallible call returns `Expected<T>` carrying an `ErrorCode`. Nothing in the API throws for bad input.
- **Tooling:** `lobster-replay` (CLI), `lobster-bench` (throughput and latency), and a CMake package (`find_package(lobster)`).

## Quick start

Requirements: a C++20 compiler (the CI matrix is GCC 13, GCC 14 and Clang 18), CMake ≥ 3.21 and Ninja. GoogleTest is taken from the system if it is installed, and otherwise fetched automatically.

```sh
# configure, build and test (Debug, -Werror)
cmake --preset debug
cmake --build --preset debug
ctest --preset debug

# the same under AddressSanitizer + UndefinedBehaviorSanitizer
cmake --preset asan && cmake --build --preset asan && ctest --preset asan

# optimised build + benchmark
cmake --preset release && cmake --build --preset release
./build/release/tools/lobster-bench --commands 2000000 --reserve 400000

# fuzz the journal codec and the engine (Clang)
cmake -S . -B build/fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DLOBSTER_BUILD_FUZZERS=ON \
      -DLOBSTER_BUILD_TESTS=OFF -DLOBSTER_BUILD_TOOLS=OFF && cmake --build build/fuzz
./build/fuzz/fuzz/lobster-fuzz-engine -dict=fuzz/journal.dict -max_total_time=60 fuzz/corpus/engine
```

Without presets:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

| CMake option | Default | Effect |
|---|---|---|
| `LOBSTER_BUILD_TESTS` | ON when top-level | GoogleTest suite and CLI smoke tests |
| `LOBSTER_BUILD_TOOLS` | ON when top-level | `lobster-replay`, `lobster-bench`, example |
| `LOBSTER_WARNINGS_AS_ERRORS` | OFF (ON in presets/CI) | `-Werror` / `/WX` |
| `LOBSTER_ENABLE_SANITIZERS` | OFF | ASan + UBSan on every target, abort on first report |
| `LOBSTER_FETCH_GTEST` | OFF | Always fetch GoogleTest (so it shares sanitizer flags) |
| `LOBSTER_BUILD_FUZZERS` | OFF | libFuzzer targets in `fuzz/` (Clang only) |
| `LOBSTER_ENABLE_COVERAGE` | OFF | `--coverage` instrumentation for gcov/gcovr |

## Using the library

```cmake
find_package(lobster 0.2 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE lobster::lobster)   # or lobster::engine, etc.
```

```cpp
#include "lobster/engine/matching_engine.hpp"

lobster::RecordingSink events;                       // or your own EventSink
lobster::MatchingEngine engine{
    lobster::EngineConfig{lobster::SelfTradePrevention::kCancelResting,
                          /*expected_resting_orders=*/100'000},
    &events};

lobster::NewOrder order;
order.id = lobster::OrderId{1};
order.account = lobster::AccountId{42};
order.side = lobster::Side::kBuy;
order.price = lobster::Price{10'050};                // integer ticks
order.quantity = lobster::Quantity{100};
order.time_in_force = lobster::TimeInForce::kImmediateOrCancel;

if (auto report = engine.submit(order)) {
  // report->status, report->filled, report->resting
} else {
  // report.error().code == ErrorCode::kInvalidPrice, kWouldCross, ...
}
```

[`examples/embed.cpp`](examples/embed.cpp) is a complete program. [`tests/package`](tests/package) is the out-of-tree consumer that CI builds against an installed copy.

## Architecture

```mermaid
flowchart LR
    subgraph core["core  (no dependencies)"]
      T[types.hpp<br/>StrongInt, Price, Quantity, ...]
      E[error.hpp / expected.hpp<br/>ErrorCode, Expected&lt;T&gt;]
    end
    subgraph book["book"]
      OB[OrderBook<br/>passive state, queries]
      PL[PriceLevel<br/>FIFO queue]
    end
    subgraph engine["engine"]
      ME[MatchingEngine<br/>matching policy, STP]
      EV[Events / EventSink]
    end
    subgraph journal["journal"]
      CO[codec<br/>text &lt;-&gt; Command/Event]
      RP[JournalWriter / replay]
    end
    tools[tools: lobster-replay, lobster-bench]

    core --> book --> engine --> journal --> tools
```

Dependencies only point one way: **core ← book ← engine ← journal**. Each module is its own static library target (`lobster::core`, `lobster::book`, …). `lobster::lobster` links all of them.

| Module | Responsibility | Key types |
|---|---|---|
| `core` | Vocabulary types, errors, contracts | `StrongInt`, `Price`, `Quantity`, `OrderId`, `Expected<T>`, `ErrorCode`, `LOBSTER_ASSERT` |
| `book` | *Passive* resting-order state: insert, remove, reduce, fill-at-best, depth, invariants, state hash. It never decides whether orders trade. | `OrderBook`, `PriceLevel`, `RestingOrder`, `LevelSummary` |
| `engine` | Matching policy: validation, IOC/FOK/post-only, replace priority rules, self-trade prevention, sequencing | `MatchingEngine`, `NewOrder`/`CancelOrder`/`ReplaceOrder`, `Event`, `ExecutionReport` |
| `journal` | Text codec, journaling, deterministic replay, event printing | `parse_command`, `format_command`, `format_event`, `JournalWriter`, `replay` |

### Order book data structures

```
bids_: std::map<Price, PriceLevel, std::greater<>>     asks_: std::map<Price, PriceLevel, std::less<>>
           │                                                       │
           ▼                                                       ▼
       PriceLevel{price, total_qty, std::list<RestingOrder>}  (FIFO = time priority)
                                         ▲
index_: std::unordered_map<OrderId, Locator{PriceLevel*, list iterator}>
```

- The best price is `begin()` of the side's map. Cancel and reduce go through the index straight to the list node, so they are O(1) once the order is found (plus an O(log L) erase if a level empties).
- `Locator` stores a raw `PriceLevel*` and a list iterator. Both stay valid because `std::map` and `std::list` never relocate nodes. For the same reason the book is move-only: a member-wise copy would leave the index pointing into the source book.

### Event flow for one command

```
submit(NewOrder)
  ├─ validate                       ──► Rejected (+ Expected error)   [no state change]
  ├─ post-only / no-liquidity / FOK pre-checks (read-only)  ──► Rejected
  ├─ Accepted
  ├─ loop: best opposite order crosses?
  │     ├─ same account & STP on   ──► Cancelled(SELF_TRADE) resting and/or stop
  │     └─ Trade (at resting price)
  └─ remainder: GTC limit ──► Rested      otherwise ──► Cancelled(UNFILLED / SELF_TRADE)
```

Every event takes the next sequence number. The `Rested` event's sequence number doubles as the order's time-priority stamp, so priority is a pure function of the command stream.

### Error handling

- **Bad input** (invalid price, unknown id, a post-only order that would cross, and so on) is returned as `Expected<T>` holding an `Error{ErrorCode, message}`. The engine also emits an `OrderRejected` event, so the event stream is a complete audit log. Rejections never change the book.
- **Programmer errors** (calling `fill_best` on an empty side, reading `error()` from a value) are contract violations. `LOBSTER_ASSERT` checks them in every build type, prints the location and aborts.
- **Exceptions** are reserved for allocation failure and for `Expected::value()` called on an error (as with `std::expected`). `OrderBook::add` gives the strong exception guarantee.

## Testing strategy

There are about 200 GoogleTest cases plus CLI smoke tests, and they run under GCC and Clang in Debug, Release and ASan+UBSan builds.

| Layer | What it covers |
|---|---|
| Unit tests | Each module's API and edge cases: boundary prices/quantities, duplicate ids, a book moved while orders are live, every codec error path (overflow, trailing tokens, CRLF), failed streams. Death tests cover contract violations. |
| Differential tests | A deliberately naive reference matcher (flat vector, linear scans) and the real engine run 3,000-command random streams for 8 seeds × 4 STP modes. After every command they must agree on the result code, the trades and the whole book in priority order, and `OrderBook::validate()` must pass. |
| Property tests | `ExecutionReport` conserves quantity, an accepted FOK is always `FILLED`, and replaying a recorded journal gives bit-identical events, statistics and state hash. |
| Fuzzing | Two libFuzzer targets run under ASan+UBSan. `lobster-fuzz-codec` checks that every parsed command survives format → parse unchanged. `lobster-fuzz-engine` replays arbitrary journals in every STP mode and checks `OrderBook::validate()` after each command. A seed corpus and grammar dictionary live in `fuzz/`. |
| Coverage | gcov line coverage of `src/` and `include/` is about 93%, and CI fails below 90%. |
| Tooling | `lobster-replay` and `lobster-bench` run as CTest smoke tests. An out-of-tree consumer builds against the installed package. |

The random generator is SplitMix64, not `std::uniform_int_distribution`, so a failing seed reproduces the same way on libstdc++, libc++ and MSVC.

## Continuous integration

[`.github/workflows/ci.yml`](.github/workflows/ci.yml) runs these jobs:

- **build-and-test:** GCC 13, GCC 14 and Clang 18, each in Debug and Release, with `-Werror` and the full warning set (`-Wconversion -Wsign-conversion -Wshadow -Wold-style-cast -Wnull-dereference …`).
- **sanitizers:** ASan + UBSan with leak detection and `-fno-sanitize-recover=all`, under GCC and Clang. GoogleTest is built with the same instrumentation.
- **static-analysis:** `clang-format --Werror` and `clang-tidy` (bugprone, cppcoreguidelines, clang-analyzer, modernize, performance, readability), with warnings treated as errors.
- **package:** `cmake --install`, then build and run [`tests/package`](tests/package) through `find_package(lobster)`.
- **fuzz:** each libFuzzer target for 60 seconds from the seed corpus. Crashing inputs are uploaded as artifacts.
- **coverage:** gcov + gcovr with a 90% line-coverage gate. The report goes to the job summary and an HTML artifact.

Pushing a `vX.Y.Z` tag runs `.github/workflows/release.yml`. It runs the ASan+UBSan suite, builds a Release install tree (headers, static libraries, CMake package and `lobster-replay`) with `scripts/package-release.sh`, and publishes it with `SHA256SUMS` and notes taken from `CHANGELOG.md`. The tag must match `project(VERSION)`. Dependabot keeps the GitHub Actions up to date.

## Journal format

A journal has one command per line, with tokens separated by whitespace. `#` starts a comment, and blank lines and CRLF line endings are accepted. Prices are integer ticks.

```text
NEW <id> <account> BUY|SELL LIMIT|MARKET <price> <qty> GTC|IOC|FOK [POST_ONLY]
CANCEL <id>
REPLACE <id> <new_price> <new_open_qty>
```

`MARKET` orders must carry price `0`. The codec checks syntax only, and the engine decides semantic validity (a negative quantity parses, then is rejected). `replay()` counts engine rejections. Malformed input stops the replay with `parse_error: line N: …`.

## Performance

`lobster-bench` measures a deterministic mixed workload: about 55% passive limits around a drifting mid, 10% marketable IOC/market orders, 25% cancels and 10% replaces. The numbers below are indicative: Release build, GCC 13, a two-core cloud VM, 2M commands, one thread.

| Configuration | Throughput | p50 | p99 | p99.9 | max |
|---|---|---|---|---|---|
| default | ~2.0–2.1 M cmd/s | ~260 ns | ~1.8 µs | ~5 µs | ~25–29 ms |
| `--reserve 400000` | ~2.2–2.3 M cmd/s | ~230 ns | ~1.8 µs | ~4.7 µs | ~0.5–1.6 ms |

The multi-millisecond maximum without reservation comes from the id index rehashing as the book grows. `EngineConfig::expected_resting_orders` removes it. Every run prints a `state_hash`, so you can check that two machines computed the same thing before comparing their speed.

## Design trade-offs

- **`std::list` per price level.** Its stable iterators give O(1) cancel and a very simple ownership story: the book owns every order by value. The cost is one heap allocation per resting order and weaker cache locality than an intrusive list over a pooled slab. The next step for latency is a slab or `std::pmr` pool with intrusive links. It is deliberately left for later, because correctness tooling (`validate()` and the differential tests) is in place to make that change safe.
- **`std::map` per side.** It costs O(log L) per new level, but it is simple and correct for sparse or volatile price grids. A dense tick-indexed array would be faster for instruments with a narrow, stable band, but would need a price-range configuration.
- **Integer ticks, no floating point.** This is required for determinism. The bounds (`kMaxPrice` = `kMaxQuantity` = 10⁹) keep `price × quantity` inside `int64`, which a `static_assert` checks.
- **Own `Expected<T>` instead of `std::expected`.** The project targets C++20. The interface mirrors the standard, so moving to C++23 is a rename.
- **Assertions are on in Release.** Continuing after a corrupted book is far worse than crashing, and each check is a single predictable branch.
- **Duplicate ids are checked only among live orders.** This keeps memory bounded over long sessions. Venues that forbid reuse within a session should enforce it upstream (a gateway usually does) or extend the engine with a bounded seen-id set.
- **Single-threaded by design.** One engine per instrument, driven by one thread. This is the usual architecture for deterministic matching. Parallelism belongs at the instrument level, outside the engine.
- **Synchronous event sink.** `EventSink::on_event` runs inline on the matching thread. A slow sink slows matching, so production sinks should hand off to a queue.

## Repository layout

```
include/lobster/{core,book,engine,journal}/   public headers
src/{core,book,engine,journal}/               implementation, one static library per module
tests/                                        GoogleTest suites, printers, package consumer
tools/  bench/  examples/                     CLI, benchmark, embedding example, sample journal
fuzz/                                         libFuzzer targets, seed corpus, grammar dictionary
scripts/                                      release packaging
cmake/                                        warning policy, sanitizers, package config
.github/workflows/ci.yml                      CI pipeline
```

## Roadmap

- A pooled, intrusive order storage behind the current `PriceLevel` interface.
- Binary journal encoding with checksums alongside the text format.
- Snapshot and restore of book state, to shorten replay of long journals.
- Iceberg (display quantity) orders.
- macOS and MSVC CI legs.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Changes to matching semantics must update the reference model in `tests/engine/differential_test.cpp` too, because the two implementations are meant to agree.

Please follow the [code of conduct](CODE_OF_CONDUCT.md), and report security problems privately as described in [SECURITY.md](SECURITY.md).

## License

MIT. See [LICENSE](LICENSE).
