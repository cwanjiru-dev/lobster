# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/). Before 1.0, minor versions may
change the API.

## [Unreleased]

### Added
- Security policy, code of conduct, structured issue forms and Dependabot updates for GitHub Actions.
- libFuzzer targets for the journal codec (format/parse round trip) and the engine (book invariants after every command, all STP modes), with a seed corpus, a grammar dictionary and a CI fuzzing job.
- `LOBSTER_ENABLE_COVERAGE` and a CI coverage job (gcovr, 90% line gate; currently about 93%).
- Tests pinning the text form of every error code and engine enum.
- Release workflow: tagging `vX.Y.Z` runs the sanitizer suite and publishes a Linux x86_64 install tree (headers, static libraries, CMake package, `lobster-replay`) with `SHA256SUMS`.

## [0.2.0] - 2026-12-04

### Added
- Self-trade prevention (`EngineConfig::self_trade_prevention`): `cancel-resting`, `cancel-aggressor`, `cancel-both`; new `CancelReason::kSelfTrade`.
- `lobster-replay --stp MODE`.
- `lobster-bench` throughput and latency benchmark, with `--reserve`.
- `EngineConfig::expected_resting_orders` / `OrderBook::reserve()` to remove index-rehash pauses (worst case about 27 ms → about 1 ms in `lobster-bench`).
- `OrderBook::executable_quantity_if()`, a per-order liquidity walk.
- `RecordingSink::last<T>()`.
- Differential test suite against a reference model, across all STP modes.
- CI: GCC 13/14 and Clang 18 matrix, ASan+UBSan, clang-format, clang-tidy, install/`find_package` check.

### Fixed
- Fill-or-kill orders could be accepted, partially filled and then cancelled when self-trade prevention was enabled. The pre-check counted the aggressor's own resting orders as liquidity.
- Release builds failed with GCC 13 `-O3 -Werror` (`-Wnull-dereference` in `Expected`).
- Journal comment lines with more than ten words were rejected as "too many tokens".

## [0.1.0] - 2026-10-27

### Added
- Core vocabulary types, `ErrorCode`, `Expected<T>`, `LOBSTER_ASSERT`.
- Price-time priority `OrderBook` with O(1) cancel, depth, `state_hash()` and `validate()`.
- `MatchingEngine`: limit/market orders, GTC/IOC/FOK, post-only, cancel and replace.
- Text journal codec, `JournalWriter`, deterministic `replay()`.
- `lobster-replay` CLI and an embedding example.

[Unreleased]: https://github.com/cwanjiru-dev/lobster/compare/v0.2.0...HEAD
[0.2.0]: https://github.com/cwanjiru-dev/lobster/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/cwanjiru-dev/lobster/releases/tag/v0.1.0
