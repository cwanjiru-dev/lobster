if(NOT LOBSTER_FETCH_GTEST)
  find_package(GTest 1.12 CONFIG QUIET)
endif()

if(NOT GTest_FOUND)
  include(FetchContent)
  message(STATUS "lobster: fetching GoogleTest v1.14.0")
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
    GIT_SHALLOW TRUE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
endif()

include(GoogleTest)

add_executable(
  lobster_tests
  core/expected_test.cpp
  core/types_test.cpp
  core/to_string_test.cpp
  book/order_book_test.cpp
  book/price_level_test.cpp
  engine/matching_engine_test.cpp
  journal/codec_test.cpp
  journal/journal_test.cpp
  engine/differential_test.cpp)

target_include_directories(lobster_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lobster_tests PRIVATE lobster::lobster GTest::gtest GTest::gtest_main)
lobster_set_warnings(lobster_tests)

gtest_discover_tests(lobster_tests DISCOVERY_TIMEOUT 60)
