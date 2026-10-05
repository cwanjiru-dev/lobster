# lobster_enable_sanitizers()
#
# Enables AddressSanitizer (incl. LeakSanitizer on Linux) and
# UndefinedBehaviorSanitizer for every target in the build, including
# fetched dependencies, so instrumentation is consistent across TUs.
# UBSan is configured to abort on the first report so tests fail loudly.
macro(lobster_enable_sanitizers)
  if(MSVC)
    add_compile_options(/fsanitize=address)
  else()
    set(_lobster_san_flags
        -fsanitize=address,undefined
        -fno-sanitize-recover=all
        -fno-omit-frame-pointer)
    add_compile_options(${_lobster_san_flags})
    add_link_options(-fsanitize=address,undefined)
  endif()
  message(STATUS "lobster: ASan + UBSan enabled")
endmacro()
