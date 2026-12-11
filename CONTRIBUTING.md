# Contributing to lobster

Thanks for taking the time to contribute. This file explains how to get a change merged with as little back-and-forth as possible.

## Before you start

- For anything larger than a bug fix, open an issue first and describe the behaviour you want. Changes to matching semantics are API changes for every downstream user.
- Small, focused pull requests are reviewed much faster than large ones.

## Development loop

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset asan  && cmake --build --preset asan  && ctest --preset asan
```

Before you push, run what CI runs:

```sh
git ls-files '*.cpp' '*.hpp' | xargs clang-format --dry-run --Werror
CXX=clang++ cmake -S . -B build/tidy -G Ninja && cmake --build build/tidy
run-clang-tidy -p build/tidy -quiet "$PWD/(src|tools|examples|bench)/"
```

Parser or matching changes should also get a fuzzing run (Clang):

```sh
cmake -S . -B build/fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DLOBSTER_BUILD_FUZZERS=ON \
      -DLOBSTER_BUILD_TESTS=OFF -DLOBSTER_BUILD_TOOLS=OFF && cmake --build build/fuzz
./build/fuzz/fuzz/lobster-fuzz-codec  -dict=fuzz/journal.dict -max_total_time=300 fuzz/corpus/codec
./build/fuzz/fuzz/lobster-fuzz-engine -dict=fuzz/journal.dict -max_total_time=300 fuzz/corpus/engine
```

If a fuzzer finds a crash, add the minimised input to the matching `fuzz/corpus/` directory along with a unit test.

## Rules of the road

- **Determinism is a feature.** The matching path must not use wall-clock time, randomness, floating point, or iteration over unordered containers. If you need a new kind of state change, add an `Event`, so that replay stays complete.
- **Errors are values.** New failure modes get an `ErrorCode`, are returned through `Expected<T>`, and must leave the engine unchanged. Reserve `LOBSTER_ASSERT` for genuine programmer errors.
- **Keep the module layering.** `core ← book ← engine ← journal`. The book stores state and the engine decides policy.
- **Test at the right level:**
  - unit tests for the API and edge cases you touched;
  - for any change to matching behaviour, a matching change to `ReferenceModel` in `tests/engine/differential_test.cpp`;
  - for any bug fix, a regression test named after the scenario, with a comment explaining the original failure.
- **No new warnings.** CI builds with `-Werror` on GCC and Clang. If a `NOLINT` is unavoidable, scope it to the specific check and explain why.

## Commit messages

Use `<area>: <imperative summary>` (for example `engine: …`, `book: …`, `journal: …`, `ci: …`, `docs: …`), keep the summary to 72 characters or fewer, and use the body to explain *why*. For bug fixes, describe the failure and how it was found.

## Releasing

1. Update `CHANGELOG.md` and the `VERSION` in the top-level `CMakeLists.txt`.
2. Tag with `git tag -a vX.Y.Z -m "lobster X.Y.Z"` and push the tag. The release workflow runs the sanitizer suite, checks that the tag matches `project(VERSION)`, and publishes the install-tree archive with `SHA256SUMS`.
