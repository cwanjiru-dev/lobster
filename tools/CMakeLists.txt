add_executable(lobster-replay lobster_replay.cpp)
target_link_libraries(lobster-replay PRIVATE lobster::lobster)
lobster_set_warnings(lobster-replay)
install(TARGETS lobster-replay)

add_executable(lobster-example-embed ${PROJECT_SOURCE_DIR}/examples/embed.cpp)
target_link_libraries(lobster-example-embed PRIVATE lobster::lobster)
lobster_set_warnings(lobster-example-embed)

if(LOBSTER_BUILD_TESTS)
  # CLI smoke tests: the example journal must replay cleanly, and bad input
  # must produce a non-zero exit status.
  add_test(NAME cli.replay_example
           COMMAND lobster-replay --quiet ${PROJECT_SOURCE_DIR}/examples/opening_auction.jrnl)
  set_tests_properties(cli.replay_example PROPERTIES PASS_REGULAR_EXPRESSION "commands=13 rejected=3 trades=5 volume=600")
  add_test(NAME cli.replay_example_stp
           COMMAND lobster-replay --quiet --stp cancel-both
                   ${PROJECT_SOURCE_DIR}/examples/opening_auction.jrnl)
  set_tests_properties(cli.replay_example_stp PROPERTIES PASS_REGULAR_EXPRESSION "commands=13")
  add_test(NAME cli.bad_stp COMMAND lobster-replay --stp sometimes -)
  set_tests_properties(cli.bad_stp PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli.missing_file COMMAND lobster-replay /nonexistent/journal)
  set_tests_properties(cli.missing_file PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli.bad_usage COMMAND lobster-replay --bogus)
  set_tests_properties(cli.bad_usage PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli.example_embed COMMAND lobster-example-embed)
  set_tests_properties(cli.example_embed PROPERTIES PASS_REGULAR_EXPRESSION "duplicate_order_id")
endif()

add_executable(lobster-bench ${PROJECT_SOURCE_DIR}/bench/lobster_bench.cpp)
target_link_libraries(lobster-bench PRIVATE lobster::lobster)
lobster_set_warnings(lobster-bench)

if(LOBSTER_BUILD_TESTS)
  add_test(NAME bench.smoke COMMAND lobster-bench --commands 20000 --stp cancel-resting)
  set_tests_properties(bench.smoke PROPERTIES PASS_REGULAR_EXPRESSION "state_hash")
endif()
