# libFuzzer targets (Clang only). Enable with -DLOBSTER_BUILD_FUZZERS=ON.
#
#   cmake -S . -B build/fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ \
#         -DCMAKE_BUILD_TYPE=Debug -DLOBSTER_BUILD_FUZZERS=ON
#   cmake --build build/fuzz
#   ./build/fuzz/fuzz/lobster-fuzz-codec  -dict=fuzz/journal.dict fuzz/corpus/codec
#   ./build/fuzz/fuzz/lobster-fuzz-engine -dict=fuzz/journal.dict fuzz/corpus/engine

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "LOBSTER_BUILD_FUZZERS requires Clang (libFuzzer)")
endif()

foreach(target codec engine)
  add_executable(lobster-fuzz-${target} ${target}_fuzz.cpp)
  target_link_libraries(lobster-fuzz-${target} PRIVATE lobster::lobster)
  # libFuzzer plus ASan/UBSan; the library targets are instrumented for
  # coverage via -fsanitize=fuzzer-no-link set at the top level.
  target_compile_options(lobster-fuzz-${target} PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_options(lobster-fuzz-${target} PRIVATE -fsanitize=fuzzer,address,undefined)
  lobster_set_warnings(lobster-fuzz-${target})
endforeach()
