# The browser: a native AVKON application around the Symbian port's WebView,
# linked through the SDK image flow and converted to an E32 EXE.
#
#   -DWEBKIT_SOURCE_DIR=…    WebKit checkout (for WebKitSymbian.h)
#   -DWEBKIT_BUILD_DIR=…     PORT=Symbian build with WebKitLegacy
#   -DDEPS_DIR=…             scripts/build-deps.sh's install directory
#   -DICU_LIBRARY_DIR=…      cross-built ICU libraries
#   -DBROWSER_STUB_ENGINE=ON a stand-in engine instead, to try the shell alone
cmake_minimum_required(VERSION 3.28)
project(browser_e32 LANGUAGES C CXX ASM)
include(SymbianApp)

set(WEBKIT_SOURCE_DIR "" CACHE PATH "WebKit source checkout")
set(WEBKIT_BUILD_DIR "" CACHE PATH "PORT=Symbian build directory")
set(DEPS_DIR "" CACHE PATH "Installed WebCore dependencies")
set(ICU_LIBRARY_DIR "" CACHE PATH "Cross-built ICU libraries")
set(JPEG_LIBRARY "${DEPS_DIR}/lib/libjpeg.a" CACHE FILEPATH "libjpeg-turbo static library")
set(BROWSER_UID3 0xE1A5C002 CACHE STRING "UID3 of browser.exe (unprotected range)")
option(BROWSER_STUB_ENGINE "Link the stand-in engine instead of WebKit" OFF)
# The engine process behind the phone's own browser (browserng/) instead of
# the browser: the same image, without AVKON.
option(BROWSER_ENGINE_PROCESS "Build browserng's engine process" OFF)
# auto: ScreenPlay, with EGL composition while a page has composited layers.
# screenplay: ScreenPlay without EGL. bitmap: window server bitmaps only.
set(BROWSER_PRESENTATION "auto" CACHE STRING "Presentation: auto, screenplay, or bitmap")
set_property(CACHE BROWSER_PRESENTATION PROPERTY STRINGS auto screenplay bitmap)
if(NOT BROWSER_PRESENTATION MATCHES "^(auto|screenplay|bitmap)$")
  message(FATAL_ERROR "BROWSER_PRESENTATION must be auto, screenplay, or bitmap")
endif()
set(browser_screenplay ON)
set(browser_try_egl OFF)
if(BROWSER_PRESENTATION STREQUAL "auto")
  set(browser_try_egl ON)
elseif(BROWSER_PRESENTATION STREQUAL "bitmap")
  set(browser_screenplay OFF)
endif()

set(shell_sources
  AuthenticationUI.cpp
  BrowserApp.cpp
  BrowserLog.cpp
  BrowserProfiler.cpp
  BrowserSettings.cpp
  ClipboardNative.cpp
  DownloadFileNative.cpp
  DownloadUI.cpp
  NetworkConnection.cpp
  PageList.cpp
  RunLoopDriver.cpp
  WebContainer.cpp)
if(BROWSER_ENGINE_PROCESS)
  set(shell_sources
    BrowserLog.cpp
    BrowserProfiler.cpp
    BrowserSettings.cpp
    ClipboardNative.cpp
    DownloadFileNative.cpp
    NetworkConnection.cpp
    RunLoopDriver.cpp
    browserng/EngineChannel.cpp
    browserng/engine/EngineDownloads.cpp
    browserng/engine/EngineProcess.cpp
    browserng/engine/EngineView.cpp
    browserng/engine/EngineTouches.cpp
    browserng/engine/EngineWindows.cpp
    browserng/engine/PageSurface.cpp)
elseif(browser_screenplay)
  list(APPEND shell_sources ScreenPlaySurface.cpp ScreenPlayUpdateSession.cpp)
endif()

# Match the engine's configured features without importing its private
# config.h into the native AVKON translation units.
set(browser_media OFF)
set(browser_compositing OFF)
set(browser_webgl OFF)
set(browser_woff2 OFF)
set(browser_web_audio OFF)
if (NOT BROWSER_STUB_ENGINE)
  if(NOT EXISTS "${WEBKIT_BUILD_DIR}/cmakeconfig.h")
    message(FATAL_ERROR "Configure WebCore before configuring the native browser")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${WEBKIT_BUILD_DIR}/cmakeconfig.h")
  foreach(feature IN ITEMS ENABLE_VIDEO USE_TEXTURE_MAPPER ENABLE_WEBGL USE_WOFF2 ENABLE_WEB_AUDIO)
    file(STRINGS "${WEBKIT_BUILD_DIR}/cmakeconfig.h" feature_enabled
      REGEX "^#define ${feature} 1$")
    if(feature_enabled)
      if(feature STREQUAL "ENABLE_VIDEO")
        set(browser_media ON)
      elseif(feature STREQUAL "USE_TEXTURE_MAPPER")
        set(browser_compositing ON)
      elseif(feature STREQUAL "ENABLE_WEBGL")
        set(browser_webgl ON)
      elseif(feature STREQUAL "ENABLE_WEB_AUDIO")
        set(browser_web_audio ON)
      else()
        set(browser_woff2 ON)
      endif()
    endif()
  endforeach()
endif()
if(browser_media)
  list(APPEND shell_sources MediaPlayers.cpp)
  if(NOT BROWSER_ENGINE_PROCESS)
    list(APPEND shell_sources MediaVolumeKeys.cpp)
  endif()
endif()

if (BROWSER_STUB_ENGINE)
  symbian_add_executable(browser SOURCES ${shell_sources} StubWebView.cpp)
else ()
  symbian_add_executable(browser SOURCES ${shell_sources} SQLiteImports.cpp)
endif ()

target_include_directories(browser PRIVATE "${WEBKIT_SOURCE_DIR}/Source/WebKitLegacy/symbian")
target_include_directories(browser PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_features(browser PRIVATE cxx_std_23)
target_compile_definitions(browser PRIVATE
  SYMBIAN_BROWSER_MEDIA=$<BOOL:${browser_media}>
  SYMBIAN_BROWSER_SCREENPLAY=$<BOOL:${browser_screenplay}>
  SYMBIAN_BROWSER_TRY_EGL=$<BOOL:${browser_try_egl}>
  SYMBIAN_BROWSER_COMPOSITING=$<BOOL:${browser_compositing}>)
# Leaves (exceptions) cross the AVKON framework, but no typeinfo: the FEP
# interfaces' type information lives in fepbase.dll, which has no proxy.
symbian_enable_native_leaves(browser SOURCES ${shell_sources})
set_property(SOURCE ${shell_sources} APPEND PROPERTY COMPILE_OPTIONS -fno-rtti)

# The SDK's Symbian::Avkon target is withheld because AknUtils.h needs a
# generated avkon.rsg; the shell does not include it, so it takes the native
# headers and ABI settings and names the import proxies itself.
# The fast runtime (scripts/build-runtime.sh) comes first, whole, so that its
# functions win over the SDK's and Open C's.
if (NOT BROWSER_STUB_ENGINE)
  target_link_libraries(browser PRIVATE --whole-archive "${DEPS_DIR}/lib/arm/libruntime.a" --no-whole-archive)
  foreach (function malloc calloc realloc free
      pthread_create pthread_exit pthread_self pthread_getspecific pthread_setspecific pthread_key_delete
      pthread_mutex_init pthread_mutex_destroy pthread_mutex_lock pthread_mutex_trylock pthread_mutex_unlock
      pthread_cond_init pthread_cond_destroy pthread_cond_wait pthread_cond_timedwait pthread_cond_signal pthread_cond_broadcast)
    target_link_options(browser PRIVATE --wrap=${function})
  endforeach ()
endif ()
target_link_libraries(browser PRIVATE SymbianNativeAbi Symbian::EUser)
# Stand-ins for two generated AVKON headers the SDK lacks (see include/).
target_include_directories(browser SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
# The original Nokia headers use redundant member qualifications. Microsoft
# extensions make __wchar_t a keyword, which Open C's sys/_types.h declares.
target_compile_options(browser PRIVATE -fms-extensions -Wno-microsoft-extra-qualification)
target_compile_definitions(browser PRIVATE __wchar_t=__symbian_wchar_t)
foreach (dll avkon cone eikcore eikcoctl eikctl eikdlg apparc apgrfx bafl efsrv fbscli bitgdi gdi ws32 etext form esock insock commdb commondialogs connmon estor hal imageconversion)
  target_link_libraries(browser PRIVATE "${SYMBIAN_SDK_PREFIX}/proxies/${dll}/${dll}.dso")
endforeach ()
if(browser_screenplay)
  foreach(dll surfacemanager)
    if(NOT EXISTS "${SYMBIAN_SDK_PREFIX}/proxies/${dll}/${dll}.dso")
      message(FATAL_ERROR "ScreenPlay requires the SDK surface API patch: missing ${dll}.dso")
    endif()
    target_link_libraries(browser PRIVATE "${SYMBIAN_SDK_PREFIX}/proxies/${dll}/${dll}.dso")
  endforeach()
endif()
if(browser_media)
  foreach(dll mediaclientaudio mediaclientvideo remconcoreapi remconinterfacebase)
    target_link_libraries(browser PRIVATE "${SYMBIAN_SDK_PREFIX}/proxies/${dll}/${dll}.dso")
  endforeach()
endif()

# WebCore is a static archive: its CMake target link interface does not cross
# into this independent SDK image project. Match the actual engine config.
if(browser_web_audio)
  target_link_libraries(browser PRIVATE
    "${SYMBIAN_SDK_PREFIX}/proxies/mediaclientaudiostream/mediaclientaudiostream.dso")
endif()

if (NOT BROWSER_STUB_ENGINE)
  set(L "${WEBKIT_BUILD_DIR}/lib")
  set(D "${DEPS_DIR}/lib")
  set(M "${SYMBIAN_SDK_PREFIX}/lib/armv6/mbedtls/lib")
  set(graphics_libraries)
  if(browser_compositing)
    list(APPEND graphics_libraries "${L}/libSymbianEGLBridge.a"
      "${SYMBIAN_SDK_PREFIX}/proxies/libegl/libegl.dso"
      "${SYMBIAN_SDK_PREFIX}/proxies/libglesv2/libglesv2.dso")
  endif()
  if(browser_webgl)
    list(APPEND graphics_libraries "${L}/libGLESv2.a" "${L}/libANGLE.a")
  endif()
  set(font_decoder_libraries)
  if(browser_woff2)
    list(APPEND font_decoder_libraries
      "${D}/libwoff2dec.a" "${D}/libwoff2common.a"
      "${D}/libbrotlidec.a" "${D}/libbrotlicommon.a")
  endif()
  target_link_libraries(browser PRIVATE
    --start-group
    "${L}/libWebKitLegacy.a"
    "${L}/libWebCore.a"
    "${L}/libPAL.a"
    "${L}/libJavaScriptCore.a"
    "${L}/libWTF.a"
    "${L}/libbmalloc.a"
    ${graphics_libraries}
    ${font_decoder_libraries}
    "${L}/libSkia.a" "${D}/libharfbuzz-icu.a" "${D}/libharfbuzz.a"
    "${D}/libfontconfig.a" "${D}/libxslt.a" "${D}/libxml2.a" "${D}/libsqlite3.a" "${D}/libpsl.a"
    "${D}/libwebpdemux.a" "${D}/libwebp.a"
    "${D}/libbrotlidec.a" "${D}/libbrotlicommon.a" "${D}/libnghttp2.a" "${D}/libtlsclient.a" "${M}/libmbedcrypto.a"
    "${ICU_LIBRARY_DIR}/libicui18n.a" "${ICU_LIBRARY_DIR}/libicuuc.a" "${ICU_LIBRARY_DIR}/libicudata.a"
    "${D}/arm/libfreetype.a" "${D}/arm/libpng.a" "${JPEG_LIBRARY}" "${D}/arm/libz.a"
    --end-group
    Symbian::Streams
    "${SYMBIAN_SDK_PREFIX}/proxies/euser/euser.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/libdl/libdl.dso")
  # Calls beyond an ARM BL's +-32 MB (or a Thumb BL's +-4 MB) go through
  # position-independent LLD thunks, which need no relocation and which the
  # E32 converter follows to the PLT (patches/symbian-native/0002).
  target_link_options(browser PRIVATE -znocopyreloc -znotext --icf=all --pic-veneer --build-id=fast)
  # Hot functions side by side: the ARM11 has a 16 KB cache and few TLB entries.
  if (BROWSER_SYMBOL_ORDER)
    target_link_options(browser PRIVATE --symbol-ordering-file=${BROWSER_SYMBOL_ORDER} --no-warn-symbol-ordering)
  endif ()
endif ()

# The SDK replaces an exception-enabled executable's layout with its own
# exe_unwind_image.ld once the target is complete; put the browser's layout,
# which keeps the same unwind sections, back afterwards.
function(browser_use_image_layout target)
  get_target_property(script ${target} SYMBIAN_IMAGE_LAYOUT)
  get_target_property(options ${target} LINK_OPTIONS)
  set(layout "${CMAKE_CURRENT_SOURCE_DIR}/browser_image.ld")
  list(TRANSFORM options REPLACE "^${script}$" "${layout}")
  set_target_properties(${target} PROPERTIES LINK_OPTIONS "${options}"
    LINK_DEPENDS "${layout}" SYMBIAN_IMAGE_LAYOUT "${layout}")
endfunction()
if (NOT BROWSER_STUB_ENGINE)
  cmake_language(DEFER CALL browser_use_image_layout browser)
endif ()

# NetworkServices (bit 13) for the connection and its sockets.
symbian_publish_executable(browser UID3 ${BROWSER_UID3} CAPABILITIES 0x2000)

if(BROWSER_ENGINE_PROCESS)
  target_compile_definitions(browser PRIVATE SYMBIAN_BROWSER_ENGINE_PROCESS=1)
  return()
endif()

# Registration and caption resources, as the SDK's packager compiles them:
# preprocess as C, then rcomp.
foreach (resource browser_reg browser_loc browser_ui)
  set(rss "${CMAKE_CURRENT_SOURCE_DIR}/${resource}.rss")
  set(rpp "${CMAKE_CURRENT_BINARY_DIR}/${resource}.rpp")
  set(rsc "${CMAKE_CURRENT_BINARY_DIR}/e32/${resource}.rsc")
  add_custom_command(OUTPUT "${rsc}"
    COMMAND "${CMAKE_C_COMPILER}" -E -P -x c
      -MMD -MF "${rpp}.d" -MT "${rsc}"
      -I "${SYMBIAN_SDK_PREFIX}/include/platform"
      -I "${SYMBIAN_SDK_PREFIX}/include/native"
      -I "${CMAKE_CURRENT_SOURCE_DIR}" "${rss}" -o "${rpp}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/e32"
    COMMAND "${SYMBIAN_SDK_PREFIX}/bin/rcomp" -u "-s${rpp}" "-o${rsc}" "-h${CMAKE_CURRENT_BINARY_DIR}/${resource}.rsg"
    DEPENDS "${rss}" DEPFILE "${rpp}.d" VERBATIM)
  list(APPEND resources "${rsc}")
endforeach ()
add_custom_target(browser_resources ALL DEPENDS ${resources})
add_dependencies(browser browser_resources)
