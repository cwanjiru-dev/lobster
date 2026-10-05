# lobster_set_warnings(<target>)
#
# Applies the project's warning policy to a target. The set is deliberately
# strict: implicit narrowing and sign conversions are a classic source of
# silent bugs in price/quantity arithmetic, so they are errors in CI.
function(lobster_set_warnings target)
  set(msvc_warnings /W4 /permissive- /w14242 /w14254 /w14263 /w14265 /w14287
                    /w14296 /w14311 /w14826 /w14905 /w14906 /w14928)

  set(common_warnings
      -Wall
      -Wextra
      -Wpedantic
      -Wshadow
      -Wconversion
      -Wsign-conversion
      -Wnon-virtual-dtor
      -Wold-style-cast
      -Wcast-align
      -Woverloaded-virtual
      -Wnull-dereference
      -Wdouble-promotion
      -Wformat=2
      -Wimplicit-fallthrough)

  set(gcc_warnings
      ${common_warnings}
      -Wmisleading-indentation
      -Wduplicated-cond
      -Wduplicated-branches
      -Wlogical-op)

  set(clang_warnings ${common_warnings} -Wextra-semi -Wunreachable-code)

  if(LOBSTER_WARNINGS_AS_ERRORS)
    list(APPEND msvc_warnings /WX)
    list(APPEND gcc_warnings -Werror)
    list(APPEND clang_warnings -Werror)
  endif()

  if(MSVC)
    target_compile_options(${target} PRIVATE ${msvc_warnings})
  elseif(CMAKE_CXX_COMPILER_ID MATCHES ".*Clang")
    target_compile_options(${target} PRIVATE ${clang_warnings})
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(${target} PRIVATE ${gcc_warnings})
  endif()
endfunction()
