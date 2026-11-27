cmake_minimum_required(VERSION 3.28)
project(dll_size_probe LANGUAGES CXX ASM)
include(SymbianApp)

# dllpart0..6.dll: 12 MiB less 64 KiB of code each, 84 MiB together (WebKit is
# about 56 MiB). Each part imports the one before, as WebCore imports
# JavaScriptCore and JavaScriptCore imports WTF. Random bytes of two bits each,
# so that the package compresses only about fourfold: EKA2L1 cannot install
# files that inflate much further.
set(pad_file "${CMAKE_BINARY_DIR}/pad.bin")
set(pad_bytes 12517376)
if(NOT EXISTS "${pad_file}")
  execute_process(COMMAND python3 -I -c
    "import random,sys; r=random.Random(808); open(sys.argv[1],'wb').write(bytes(0x40|r.getrandbits(2) for _ in range(12<<20)))"
    "${pad_file}" COMMAND_ERROR_IS_FATAL ANY)
endif()
set(uid 0xE1A5C3C1)
foreach(part RANGE 6)
  symbian_add_dynamic_library(dllpart${part} SOURCES pad.cpp UID3 ${uid})
  math(EXPR previous "${part} - 1")
  target_compile_definitions(dllpart${part} PRIVATE PART=${part} PREVIOUS=${previous}
      PAD_BYTES=${pad_bytes} "PAD_FILE=\"${pad_file}\"")
  target_compile_options(dllpart${part} PRIVATE -marm -O2)
  if(part GREATER 0)
    target_link_libraries(dllpart${part} PRIVATE dllpart${previous})
  endif()
  math(EXPR uid "${uid} + 1" OUTPUT_FORMAT HEXADECIMAL)
endforeach()

symbian_add_executable(dllshell shell.cpp)
target_compile_options(dllshell PRIVATE -marm -O2)
target_link_libraries(dllshell PRIVATE dllpart6)
symbian_publish_executable(dllshell UID3 ${uid} CAPABILITIES 0 PROJECT_DLLS RUNTIME)

symbian_add_executable(dllprobe probe.cpp)
target_compile_options(dllprobe PRIVATE -marm -O2)
target_link_libraries(dllprobe PRIVATE Symbian::EUser
    "${SYMBIAN_SDK_PREFIX}/proxies/efsrv/efsrv.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/hal/hal.dso")
symbian_publish_executable(dllprobe UID3 0xE1A5C3C0 CAPABILITIES 0)
