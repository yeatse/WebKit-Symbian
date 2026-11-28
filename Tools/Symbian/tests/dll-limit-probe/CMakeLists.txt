cmake_minimum_required(VERSION 3.28)
project(dll_limit_probe LANGUAGES CXX ASM)
include(SymbianApp)

# Independent DLLs that bracket the per-image limit between 12 MiB of code,
# which loads from E:, and 16 MiB, which does not:
#   dlllimcNNN.dll   NNN/10 MiB of code, in 0.5 MiB steps;
#   dlllimcNNNd.dll  the same plus 0.75 MiB of data, more than one step, so
#                    that it tells whether data counts towards the limit;
#   dlllimr120.dll   12 MiB of code with 192k code relocations, twice as
#                    many as the largest WebKit DLL.
# Random bytes of two bits each, as in dll-size-probe, compress fourfold.
set(pad_file "${CMAKE_BINARY_DIR}/pad.bin")
if(NOT EXISTS "${pad_file}")
  execute_process(COMMAND python3 -I -c
    "import random,sys; r=random.Random(808); open(sys.argv[1],'wb').write(bytes(0x40|r.getrandbits(2) for _ in range(16<<20)))"
    "${pad_file}" COMMAND_ERROR_IS_FATAL ANY)
endif()

set(uid 0xE1A5C3E1)
set(names "")
function(limit_dll name code_bytes data_bytes reloc_words)
  symbian_add_dynamic_library(${name} SOURCES limit.cpp UID3 ${uid})
  target_compile_definitions(${name} PRIVATE CODE_BYTES=${code_bytes}u
      DATA_BYTES=${data_bytes} RELOC_WORDS=${reloc_words} "PAD_FILE=\"${pad_file}\"")
  target_compile_options(${name} PRIVATE -marm -O2)
  math(EXPR next "${uid} + 1" OUTPUT_FORMAT HEXADECIMAL)
  set(uid ${next} PARENT_SCOPE)
  set(names "${names}    \"${name}.dll\",\n" PARENT_SCOPE)
  list(APPEND limit_targets ${name})
  set(limit_targets ${limit_targets} PARENT_SCOPE)
endfunction()

foreach(tenths 125 130 135 140 145 150 155 160)
  math(EXPR code_bytes "${tenths} * 1048576 / 10")
  limit_dll(dlllimc${tenths} ${code_bytes} 0 0)
  limit_dll(dlllimc${tenths}d ${code_bytes} 786432 0)
endforeach()
limit_dll(dlllimr120 12582912 0 196608)

file(WRITE "${CMAKE_BINARY_DIR}/dlllimits.h.in" "static const char* const kLimitDlls[] = {\n${names}};\n")
configure_file("${CMAKE_BINARY_DIR}/dlllimits.h.in" "${CMAKE_BINARY_DIR}/dlllimits.h" COPYONLY)

symbian_add_executable(dlllimit probe.cpp)
target_include_directories(dlllimit PRIVATE "${CMAKE_BINARY_DIR}")
target_compile_options(dlllimit PRIVATE -marm -O2)
target_link_libraries(dlllimit PRIVATE Symbian::EUser
    "${SYMBIAN_SDK_PREFIX}/proxies/efsrv/efsrv.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/hal/hal.dso")
add_dependencies(dlllimit ${limit_targets})
symbian_publish_executable(dlllimit UID3 0xE1A5C3E0 CAPABILITIES 0)
