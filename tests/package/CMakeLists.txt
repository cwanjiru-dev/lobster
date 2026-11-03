# Out-of-tree consumer used by CI to prove the installed CMake package works:
#   cmake --install build --prefix <prefix>
#   cmake -S tests/package -B build-consumer -DCMAKE_PREFIX_PATH=<prefix>
cmake_minimum_required(VERSION 3.21)
project(lobster_package_consumer LANGUAGES CXX)

find_package(lobster 0.1 CONFIG REQUIRED)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE lobster::lobster)

enable_testing()
add_test(NAME consumer COMMAND consumer)
