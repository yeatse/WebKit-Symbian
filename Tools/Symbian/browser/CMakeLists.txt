# The browser's programs, linked through the SDK image flow to E32 images:
#
#   brwebkit.exe       the engine process, around the Symbian port's WebView
#   browser.exe        the AVKON program that shows its pages
#   brwebkitsetup.exe  puts the library of facade/ into the phone's own browser
#
#   -DWEBKIT_SOURCE_DIR=…    WebKit checkout (for WebKitSymbian.h)
#   -DWEBKIT_BUILD_DIR=…     PORT=Symbian build with WebKitLegacy
#   -DDEPS_DIR=…             scripts/build-deps.sh's install directory
#   -DICU_LIBRARY_DIR=…      cross-built ICU libraries
#   -DBROWSER_ENGINE=OFF     without the engine, which takes long to link
cmake_minimum_required(VERSION 3.28)
project(browser_e32 LANGUAGES C CXX ASM)
include(SymbianApp)

set(WEBKIT_SOURCE_DIR "" CACHE PATH "WebKit source checkout")
set(WEBKIT_BUILD_DIR "" CACHE PATH "PORT=Symbian build directory")
set(DEPS_DIR "" CACHE PATH "Installed WebCore dependencies")
set(ICU_LIBRARY_DIR "" CACHE PATH "Cross-built ICU libraries")
set(JPEG_LIBRARY "${DEPS_DIR}/lib/libjpeg.a" CACHE FILEPATH "libjpeg-turbo static library")
option(BROWSER_ENGINE "Build the engine process" ON)

set(client_sources
  client/EngineChannel.cpp
  client/EngineClient.cpp
  client/PageImage.cpp
  client/PageInput.cpp
  client/PageWindow.cpp
  client/Trace.cpp
  client/VolumeKeys.cpp)

# The settings of a program with native code that can leave.
function(browser_native_program target)
  cmake_parse_arguments(PARSE_ARGV 1 PROGRAM "" "" "SOURCES;PROXIES")
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
  target_compile_features(${target} PRIVATE cxx_std_23)
  # Leaves (exceptions) cross the AVKON framework, but no typeinfo: the FEP
  # interfaces' type information lives in fepbase.dll, which has no proxy.
  symbian_enable_native_leaves(${target} SOURCES ${PROGRAM_SOURCES})
  set_property(SOURCE ${PROGRAM_SOURCES} APPEND PROPERTY COMPILE_OPTIONS -fno-rtti)
  # The SDK's Symbian::Avkon target is withheld because AknUtils.h needs a
  # generated avkon.rsg; these programs do not include it, so they take the
  # native headers and ABI settings and name the import proxies themselves.
  target_link_libraries(${target} PRIVATE SymbianNativeAbi Symbian::EUser)
  # Stand-ins for two generated AVKON headers the SDK lacks.
  target_include_directories(${target} SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shell/include")
  # The original Nokia headers use redundant member qualifications. Microsoft
  # extensions make __wchar_t a keyword, which Open C's sys/_types.h declares.
  target_compile_options(${target} PRIVATE -fms-extensions -Wno-microsoft-extra-qualification)
  target_compile_definitions(${target} PRIVATE __wchar_t=__symbian_wchar_t)
  foreach (dll IN LISTS PROGRAM_PROXIES)
    target_link_libraries(${target} PRIVATE "${SYMBIAN_SDK_PREFIX}/proxies/${dll}/${dll}.dso")
  endforeach ()
endfunction()

# The browser

set(shell_sources
  shell/BrowserApp.cpp
  shell/ContextMenu.cpp
  shell/PageList.cpp
  shell/PageView.cpp
  shell/SystemBrowser.cpp
  ${client_sources})
symbian_add_executable(browser SOURCES ${shell_sources})
browser_native_program(browser SOURCES ${shell_sources}
  PROXIES avkon cone eikcore eikcoctl eikctl eikdlg apparc apgrfx bafl efsrv fbscli bitgdi gdi ws32
    etext form commondialogs commonui apmime hal remconcoreapi remconinterfacebase)
symbian_publish_executable(browser UID3 0xE1A5C002 CAPABILITIES 0x2000)

# Registration and caption resources, as the SDK's packager compiles them:
# preprocess as C, then rcomp.
function(browser_resource output resource)
  set(rss "${CMAKE_CURRENT_SOURCE_DIR}/shell/${resource}.rss")
  set(rpp "${CMAKE_CURRENT_BINARY_DIR}/${output}.rpp")
  set(rsc "${CMAKE_CURRENT_BINARY_DIR}/e32/${output}")
  add_custom_command(OUTPUT "${rsc}"
    COMMAND "${CMAKE_C_COMPILER}" -E -P -x c ${ARGN}
      -MMD -MF "${rpp}.d" -MT "${rsc}"
      -I "${SYMBIAN_SDK_PREFIX}/include/platform"
      -I "${SYMBIAN_SDK_PREFIX}/include/native"
      -I "${CMAKE_CURRENT_SOURCE_DIR}/shell" "${rss}" -o "${rpp}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/e32"
    COMMAND "${SYMBIAN_SDK_PREFIX}/bin/rcomp" -u "-s${rpp}" "-o${rsc}" "-h${CMAKE_CURRENT_BINARY_DIR}/${resource}.rsg"
    DEPENDS "${rss}" DEPFILE "${rpp}.d" VERBATIM)
  set(resources ${resources} "${rsc}" PARENT_SCOPE)
endfunction()
browser_resource(browser_reg.rsc browser_reg)
foreach (resource browser_loc browser_ui)
  browser_resource(${resource}.rsc ${resource})
  # The phone takes the file of its language, 31 for Chinese.
  browser_resource(${resource}.r31 ${resource} -DCHINESE)
endforeach ()
set(icon "${CMAKE_CURRENT_BINARY_DIR}/e32/browser_aif.mif")
set(icon_source "${CMAKE_CURRENT_SOURCE_DIR}/shell/browser_aif.svg")
set(make_mif "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/make-mif.py")
add_custom_command(OUTPUT "${icon}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/e32"
  COMMAND python3 "${make_mif}" "${icon}" "${icon_source}"
  DEPENDS "${icon_source}" "${make_mif}" VERBATIM)
add_custom_target(browser_resources ALL DEPENDS ${resources} "${icon}")
add_dependencies(browser browser_resources)

# The program that writes to \sys\bin. The SDK's converter does not give out
# the capabilities for that; build-browser.sh sets them.
symbian_add_import_executable(brwebkitsetup STARTUP setup/startup.S SOURCES setup/Setup.cpp)
target_include_directories(brwebkitsetup SYSTEM PRIVATE
  $<TARGET_PROPERTY:SymbianNativeAbi,INTERFACE_INCLUDE_DIRECTORIES>
  $<TARGET_PROPERTY:SymbianRuntime,INTERFACE_INCLUDE_DIRECTORIES>)
target_compile_definitions(brwebkitsetup PRIVATE
  $<TARGET_PROPERTY:SymbianNativeAbi,INTERFACE_COMPILE_DEFINITIONS>
  $<TARGET_PROPERTY:SymbianRuntime,INTERFACE_COMPILE_DEFINITIONS>)
target_compile_options(brwebkitsetup PRIVATE $<TARGET_PROPERTY:SymbianRuntime,INTERFACE_COMPILE_OPTIONS>
  -fno-exceptions -fno-builtin)
target_link_options(brwebkitsetup PRIVATE --gc-sections)
target_link_libraries(brwebkitsetup PRIVATE
  "${SYMBIAN_SDK_PREFIX}/proxies/euser/euser.dso" "${SYMBIAN_SDK_PREFIX}/proxies/efsrv/efsrv.dso")
# symbian_add_executable() has this from its last step, which adds the runtime.
cmake_language(DEFER CALL _symbian_write_application_libraries brwebkitsetup)
symbian_publish_executable(brwebkitsetup UID3 0xE1A5C006)

if(NOT BROWSER_ENGINE)
  return()
endif()

# The engine

set(engine_sources
  client/EngineChannel.cpp
  engine/BrowserLog.cpp
  engine/BrowserProfiler.cpp
  engine/BrowserSettings.cpp
  engine/ClipboardNative.cpp
  engine/DownloadFileNative.cpp
  engine/EngineDownloads.cpp
  engine/EngineProcess.cpp
  engine/EngineTouches.cpp
  engine/EngineView.cpp
  engine/EngineWindows.cpp
  engine/NetworkConnection.cpp
  engine/PageSurface.cpp
  engine/RunLoopDriver.cpp
  engine/SystemLabels.cpp)

# Match the engine's configured features without importing its private
# config.h into the native translation units.
set(browser_media OFF)
set(browser_compositing OFF)
set(browser_webgl OFF)
set(browser_woff2 OFF)
set(browser_web_audio OFF)
if(NOT EXISTS "${WEBKIT_BUILD_DIR}/cmakeconfig.h")
  message(FATAL_ERROR "Configure WebCore before configuring the engine process")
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
if(browser_media)
  list(APPEND engine_sources engine/MediaPlayers.cpp engine/VideoLibrary.cpp)
endif()

symbian_add_executable(brwebkit SOURCES ${engine_sources} engine/SQLiteImports.cpp)
target_include_directories(brwebkit PRIVATE "${WEBKIT_SOURCE_DIR}/Source/WebKitLegacy/symbian")
target_include_directories(brwebkit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_compile_definitions(brwebkit PRIVATE
  SYMBIAN_BROWSER_MEDIA=$<BOOL:${browser_media}>
  SYMBIAN_BROWSER_COMPOSITING=$<BOOL:${browser_compositing}>)
# The fast runtime (scripts/build-runtime.sh) comes first, whole, so that its
# functions win over the SDK's and Open C's.
target_link_libraries(brwebkit PRIVATE --whole-archive "${DEPS_DIR}/lib/arm/libruntime.a" --no-whole-archive)
foreach (function malloc calloc realloc free
    pthread_create pthread_exit pthread_self pthread_getspecific pthread_setspecific pthread_key_delete
    pthread_mutex_init pthread_mutex_destroy pthread_mutex_lock pthread_mutex_trylock pthread_mutex_unlock
    pthread_cond_init pthread_cond_destroy pthread_cond_wait pthread_cond_timedwait pthread_cond_signal pthread_cond_broadcast)
  target_link_options(brwebkit PRIVATE --wrap=${function})
endforeach ()
browser_native_program(brwebkit SOURCES ${engine_sources}
  PROXIES cone apgrfx bafl efsrv fbscli bitgdi gdi ws32 etext form esock insock commdb connmon
    estor hal imageconversion)
if(browser_media)
  target_link_libraries(brwebkit PRIVATE "${SYMBIAN_SDK_PREFIX}/proxies/mediaclientaudio/mediaclientaudio.dso")
endif()
if(browser_web_audio)
  target_link_libraries(brwebkit PRIVATE
    "${SYMBIAN_SDK_PREFIX}/proxies/mediaclientaudiostream/mediaclientaudiostream.dso")
endif()

# WebCore is a static archive: its CMake target link interface does not cross
# into this independent SDK image project. Match the actual engine config.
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
target_link_libraries(brwebkit PRIVATE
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
target_link_options(brwebkit PRIVATE -znocopyreloc -znotext --icf=all --pic-veneer --build-id=fast)
# Hot functions side by side: the ARM11 has a 16 KB cache and few TLB entries.
if (BROWSER_SYMBOL_ORDER)
  target_link_options(brwebkit PRIVATE --symbol-ordering-file=${BROWSER_SYMBOL_ORDER} --no-warn-symbol-ordering)
endif ()

# Counters for profile/: without debug information, or the image is too large
# for the converter.
if (BROWSER_PROFILE_RUNTIME)
  target_link_options(brwebkit PRIVATE --undefined=__llvm_profile_runtime --strip-debug)
  target_link_libraries(brwebkit PRIVATE "${BROWSER_PROFILE_RUNTIME}")
endif ()

# The SDK replaces an exception-enabled executable's layout with its own
# exe_unwind_image.ld once the target is complete; put the engine's layout,
# which keeps the same unwind sections, back afterwards.
function(browser_use_image_layout target)
  get_target_property(script ${target} SYMBIAN_IMAGE_LAYOUT)
  get_target_property(options ${target} LINK_OPTIONS)
  set(layout "${CMAKE_CURRENT_SOURCE_DIR}/engine/browser_image.ld")
  list(TRANSFORM options REPLACE "^${script}$" "${layout}")
  set_target_properties(${target} PROPERTIES LINK_OPTIONS "${options}"
    LINK_DEPENDS "${layout}" SYMBIAN_IMAGE_LAYOUT "${layout}")
endfunction()
cmake_language(DEFER CALL browser_use_image_layout brwebkit)

# NetworkServices (bit 13) for the connection and its sockets.
symbian_publish_executable(brwebkit UID3 0xE1A5C003 CAPABILITIES 0x2000)
