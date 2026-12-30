if(NOT WEFT_SANITIZER MATCHES "^(address|undefined|thread)$")
  message(FATAL_ERROR "Unknown WEFT_SANITIZER '${WEFT_SANITIZER}'; use address, undefined, or thread.")
endif()

if(WIN32 AND NOT WEFT_SANITIZER STREQUAL "address")
  message(FATAL_ERROR "The '${WEFT_SANITIZER}' sanitizer preset requires a supported non-Windows toolchain.")
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  if(NOT WEFT_SANITIZER STREQUAL "address")
    message(FATAL_ERROR "MSVC only supports AddressSanitizer. Use Clang or GCC for '${WEFT_SANITIZER}'.")
  endif()
  # CMake's default Debug runtime checks conflict with ASan.
  string(REGEX REPLACE "(^| )[/-]RTC1( |$)" " "
         CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  set(weft_sanitizer_compile_options /fsanitize=address)
  # MSVC selects the ASan runtime from the instrumented object files.
  set(weft_sanitizer_link_options /INCREMENTAL:NO)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND
       CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
  message(FATAL_ERROR "Use MSVC for the AddressSanitizer preset on Windows.")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
  set(weft_sanitizer_compile_options "-fsanitize=${WEFT_SANITIZER}" -fno-omit-frame-pointer)
  set(weft_sanitizer_link_options "-fsanitize=${WEFT_SANITIZER}")
  if(WEFT_SANITIZER STREQUAL "undefined")
    list(APPEND weft_sanitizer_compile_options -fno-sanitize-recover=undefined)
  endif()
else()
  message(FATAL_ERROR "Sanitizers are not configured for ${CMAKE_CXX_COMPILER_ID}.")
endif()

include(CheckCXXSourceCompiles)
include(CMakePushCheckState)

function(weft_check_sanitizer)
  cmake_push_check_state(RESET)
  set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
  string(JOIN " " CMAKE_REQUIRED_FLAGS ${weft_sanitizer_compile_options})
  set(CMAKE_REQUIRED_LINK_OPTIONS ${weft_sanitizer_link_options})
  unset(weft_sanitizer_available CACHE)
  check_cxx_source_compiles([=[
    int main(int argc, char** argv) {
      return argv[argc - 1][0] == 0;
    }
  ]=] weft_sanitizer_available)
  cmake_pop_check_state()
  if(NOT weft_sanitizer_available)
    message(FATAL_ERROR
      "Cannot compile and link with WEFT_SANITIZER=${WEFT_SANITIZER}. "
      "Check that the compiler and sanitizer runtime support this target.")
  endif()
endfunction()

weft_check_sanitizer()
add_compile_options(${weft_sanitizer_compile_options})
add_link_options(${weft_sanitizer_link_options})
