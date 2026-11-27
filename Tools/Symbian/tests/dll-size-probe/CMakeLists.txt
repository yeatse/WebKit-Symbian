cmake_minimum_required(VERSION 3.28)
project(dll_size_probe LANGUAGES CXX ASM)
include(SymbianApp)

# dllprobe<size>.dll: <size> MiB of code (4 and 12 stay just under). The
# converter takes at most 64 MiB, and WebKit in one DLL would be about 56 MiB.
# Random bytes of two bits each, so that the package compresses only about
# fourfold: EKA2L1 cannot install files that inflate much further.
set(pad_file "${CMAKE_BINARY_DIR}/pad.bin")
if(NOT EXISTS "${pad_file}")
  execute_process(COMMAND python3 -I -c
    "import random,sys; r=random.Random(808); open(sys.argv[1],'wb').write(bytes(0x40|r.getrandbits(2) for _ in range(56<<20)))"
    "${pad_file}" COMMAND_ERROR_IS_FATAL ANY)
endif()
set(uid 0xE1A5C3C1)
foreach(size 4 12 16 32 56)
  math(EXPR bytes "${size} * 1048576")
  if(size LESS 16)
    math(EXPR bytes "${bytes} - 65536")
  endif()
  symbian_add_dynamic_library(dllprobe${size} SOURCES pad.cpp UID3 ${uid})
  target_compile_definitions(dllprobe${size} PRIVATE PAD_BYTES=${bytes} "PAD_FILE=\"${pad_file}\"")
  target_compile_options(dllprobe${size} PRIVATE -marm -O2)
  math(EXPR uid "${uid} + 1" OUTPUT_FORMAT HEXADECIMAL)
endforeach()

foreach(size 16 56)
  symbian_add_executable(dllshell${size} shell.cpp)
  target_compile_options(dllshell${size} PRIVATE -marm -O2)
  target_link_libraries(dllshell${size} PRIVATE dllprobe${size})
  symbian_publish_executable(dllshell${size} UID3 ${uid} CAPABILITIES 0 PROJECT_DLLS RUNTIME)
  math(EXPR uid "${uid} + 1" OUTPUT_FORMAT HEXADECIMAL)
endforeach()

symbian_add_executable(dllprobe probe.cpp)
target_compile_options(dllprobe PRIVATE -marm -O2)
target_link_libraries(dllprobe PRIVATE Symbian::EUser
    "${SYMBIAN_SDK_PREFIX}/proxies/efsrv/efsrv.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/hal/hal.dso")
symbian_publish_executable(dllprobe UID3 0xE1A5C3C0 CAPABILITIES 0)
