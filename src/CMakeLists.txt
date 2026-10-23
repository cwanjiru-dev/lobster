# Each module is its own static library with an explicit dependency edge.
# The layering is strictly one-directional:
#
#   core  <-  book  <-  engine  <-  journal
#
# `lobster::lobster` is an umbrella target that links everything.

function(lobster_add_module name)
  cmake_parse_arguments(ARG "" "" "SOURCES;DEPENDS" ${ARGN})
  add_library(lobster_${name} ${ARG_SOURCES})
  add_library(lobster::${name} ALIAS lobster_${name})
  target_compile_features(lobster_${name} PUBLIC cxx_std_20)
  target_include_directories(
    lobster_${name} PUBLIC $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
                           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
  if(ARG_DEPENDS)
    target_link_libraries(lobster_${name} PUBLIC ${ARG_DEPENDS})
  endif()
  set_target_properties(lobster_${name} PROPERTIES EXPORT_NAME ${name})
  lobster_set_warnings(lobster_${name})
  install(TARGETS lobster_${name} EXPORT lobsterTargets)
endfunction()

include(GNUInstallDirs)

lobster_add_module(core SOURCES core/error.cpp)
lobster_add_module(book SOURCES book/price_level.cpp book/order_book.cpp DEPENDS lobster::core)
lobster_add_module(engine SOURCES engine/matching_engine.cpp DEPENDS lobster::book)
lobster_add_module(journal SOURCES journal/codec.cpp journal/journal.cpp DEPENDS lobster::engine)

add_library(lobster_lobster INTERFACE)
add_library(lobster::lobster ALIAS lobster_lobster)
set_target_properties(lobster_lobster PROPERTIES EXPORT_NAME lobster)
target_link_libraries(lobster_lobster INTERFACE lobster::core lobster::book lobster::engine lobster::journal)
install(TARGETS lobster_lobster EXPORT lobsterTargets)
