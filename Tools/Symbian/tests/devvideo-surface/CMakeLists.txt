cmake_minimum_required(VERSION 3.28)
project(devvideo_surface LANGUAGES CXX ASM)
include(SymbianApp)
set(sources main.cpp VideoSurfaceSink.cpp)
symbian_add_executable(devvideosurface ${sources})
symbian_enable_native_leaves(devvideosurface SOURCES ${sources})
target_compile_options(devvideosurface PRIVATE -marm)
target_include_directories(devvideosurface SYSTEM PRIVATE "${SYMBIAN_SDK_PREFIX}/include/native"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../patches/sdk-0.3.0/include/native"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../patches/sdk-0.3.0/screenplay/include/native")
target_include_directories(devvideosurface PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../browser")
target_link_libraries(devvideosurface PRIVATE Symbian::EUser
    "${SYMBIAN_SDK_PREFIX}/proxies/efsrv/efsrv.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/hal/hal.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/ecom/ecom.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/devvideo/devvideo.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/ws32/ws32.dso")
symbian_publish_executable(devvideosurface UID3 0xE1A5C3B7 CAPABILITIES 0)
