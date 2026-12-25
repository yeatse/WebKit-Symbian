cmake_minimum_required(VERSION 3.28)
project(devvideo_probe LANGUAGES CXX ASM)
include(SymbianApp)
symbian_add_executable(devvideoprobe probe.cpp)
symbian_enable_native_leaves(devvideoprobe SOURCES probe.cpp)
target_compile_options(devvideoprobe PRIVATE -marm)
target_include_directories(devvideoprobe SYSTEM PRIVATE "${SYMBIAN_SDK_PREFIX}/include/native")
target_link_libraries(devvideoprobe PRIVATE Symbian::EUser
    "${SYMBIAN_SDK_PREFIX}/proxies/efsrv/efsrv.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/hal/hal.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/ecom/ecom.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/devvideo/devvideo.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/mediaclientvideo/mediaclientvideo.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/ws32/ws32.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/fbscli/fbscli.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/gdi/gdi.dso")
symbian_publish_executable(devvideoprobe UID3 0xE1A5C3B6 CAPABILITIES 0)
