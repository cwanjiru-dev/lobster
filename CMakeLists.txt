cmake_minimum_required(VERSION 3.21)

project(
  lobster
  VERSION 0.1.0
  DESCRIPTION "Deterministic limit order book and matching engine"
  HOMEPAGE_URL "https://github.com/cwanjiru-dev/lobster"
  LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

# --------------------------------------------------------------------------
# Options
# --------------------------------------------------------------------------
option(LOBSTER_BUILD_TESTS "Build the unit test suite" ${PROJECT_IS_TOP_LEVEL})
option(LOBSTER_BUILD_TOOLS "Build command-line tools and benchmarks" ${PROJECT_IS_TOP_LEVEL})
option(LOBSTER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(LOBSTER_ENABLE_SANITIZERS "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(LOBSTER_FETCH_GTEST "Always fetch GoogleTest instead of using a system copy" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CompilerWarnings)
include(Sanitizers)

if(LOBSTER_ENABLE_SANITIZERS)
  lobster_enable_sanitizers()
endif()

add_subdirectory(src)

if(LOBSTER_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(LOBSTER_BUILD_TOOLS)
  add_subdirectory(tools)
endif()

# --------------------------------------------------------------------------
# Install / package export
# --------------------------------------------------------------------------
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(
  EXPORT lobsterTargets
  NAMESPACE lobster::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/lobster)

configure_package_config_file(
  cmake/lobsterConfig.cmake.in "${PROJECT_BINARY_DIR}/lobsterConfig.cmake"
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/lobster)
write_basic_package_version_file(
  "${PROJECT_BINARY_DIR}/lobsterConfigVersion.cmake"
  COMPATIBILITY SameMinorVersion)
install(FILES "${PROJECT_BINARY_DIR}/lobsterConfig.cmake"
              "${PROJECT_BINARY_DIR}/lobsterConfigVersion.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/lobster)
