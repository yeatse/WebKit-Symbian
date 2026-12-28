include(platform/Adwaita.cmake)
include(platform/Skia.cmake)
include(platform/ImageDecoders.cmake)
include(platform/MbedTLS.cmake)
include(platform/TextureMapper.cmake)
include(platform/SymbianWebGL.cmake)
include(SymbianNativeGraphics)

# Compile the native EGL boundary without ANGLE's include directories.
add_library(SymbianEGLBridge STATIC platform/symbian/SymbianEGL.cpp)
target_include_directories(SymbianEGLBridge SYSTEM PRIVATE
    "${SYMBIAN_SDK_PREFIX}/include/graphics")
target_link_libraries(SymbianEGLBridge PRIVATE SymbianNative::EGL)

list(APPEND WebCore_SOURCES
    platform/graphics/PlatformDisplay.cpp
    platform/graphics/egl/GLContext.cpp
    platform/graphics/egl/GLContextWrapper.cpp
    platform/graphics/egl/GLDisplay.cpp
    platform/graphics/egl/GLFence.cpp
    platform/graphics/egl/GLFenceEGL.cpp
    platform/graphics/egl/GLFenceGL.cpp
    platform/symbian/PlatformDisplaySymbian.cpp
)

list(APPEND WebCore_SYSTEM_INCLUDE_DIRECTORIES
    "${THIRDPARTY_DIR}/ANGLE/include")
list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBCORE_DIR}/platform/graphics/egl"
    "${WEBCORE_DIR}/platform/graphics/texmap/coordinated")
list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    platform/image-decoders/ScalableImageDecoder.h
    platform/image-decoders/ScalableImageDecoderFrame.h
    platform/symbian/PlatformDisplaySymbian.h
    platform/graphics/Damage.h
    platform/graphics/skia/SkiaNativeTile.h
    platform/graphics/texmap/coordinated/CoordinatedPlatformLayerBuffer.h
    platform/graphics/texmap/coordinated/CoordinatedPlatformLayerBufferHolePunch.h
)
list(APPEND WebCore_LIBRARIES
    SymbianEGLBridge SymbianNative::EGL SymbianNative::GLES2)

list(APPEND WebCore_UNIFIED_SOURCE_LIST_FILES
    "SourcesSymbian.txt"
)

list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBCORE_DIR}/crypto/mbedtls"
    "${WEBCORE_DIR}/platform/adwaita"
    "${WEBCORE_DIR}/platform/generic"
    "${WEBCORE_DIR}/platform/graphics/opengl"
    "${WEBCORE_DIR}/platform/graphics/opentype"
    "${WEBCORE_DIR}/platform/mediacapabilities"
    "${WEBCORE_DIR}/platform/symbian"
    "${WEBCORE_DIR}/platform/video-codecs"
)

# The network runs on the phone's HTTP framework. The parts of the curl
# backend that do not depend on its transport are shared with it.
list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBCORE_DIR}/platform/network/curl"
    "${WEBCORE_DIR}/platform/network/symbian"
    "${CMAKE_SOURCE_DIR}/Tools/Symbian/tls"
    "${SYMBIAN_NGHTTP2_INCLUDE_DIR}"
)
list(APPEND WebCore_SOURCES
    platform/network/curl/AuthenticationChallengeCurl.cpp
    platform/network/curl/CertificateInfoCurl.cpp
    platform/network/curl/CookieJarDB.cpp
    platform/network/curl/CookieStorageCurl.cpp
    platform/network/curl/CookieUtil.cpp
    platform/network/curl/CurlFormDataStream.cpp
    platform/network/curl/CurlMultipartHandle.cpp
    platform/network/curl/DNSResolveQueueCurl.cpp
    platform/network/curl/NetworkStorageSessionCurl.cpp
    platform/network/curl/ProtectionSpaceCurl.cpp
    platform/network/curl/PublicSuffixStoreCurl.cpp
    platform/network/curl/ResourceRequestCurl.cpp
    platform/network/curl/ResourceResponseCurl.cpp
    platform/network/symbian/ResourceErrorSymbian.cpp
    platform/network/symbian/ResourceHandleSymbian.cpp
    bindings/js/SymbianBytecodeCache.cpp
    platform/network/symbian/SymbianHTTPAuthentication.cpp
    platform/network/symbian/SymbianHTTPCache.cpp
    platform/network/symbian/SymbianHTTPDecoder.cpp
    platform/network/symbian/SymbianHTTPPool.cpp
    platform/network/symbian/SymbianHTTPRequest.cpp
    platform/network/symbian/SymbianNetworkNative.cpp
    platform/network/symbian/SymbianNetworkThread.cpp
    platform/network/symbian/SymbianSocketChannel.cpp
    inspector/LegacyWebSocketInspectorInstrumentation.cpp
    platform/network/ResourceHandle.cpp
    platform/network/SynchronousLoaderClient.cpp
)
list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    platform/network/curl/AuthenticationChallenge.h
    platform/network/curl/CertificateInfo.h
    platform/network/curl/CookieJarDB.h
    platform/network/curl/CookieUtil.h
    platform/network/curl/DNSResolveQueueCurl.h
    platform/network/curl/ProtectionSpaceCurl.h
    platform/network/curl/ResourceError.h
    platform/network/curl/ResourceRequest.h
    platform/network/curl/ResourceResponse.h
    platform/network/symbian/SymbianHTTPCache.h
    platform/network/symbian/SymbianHTTPRequestClient.h
    platform/network/symbian/SymbianNetworkNative.h
    platform/network/symbian/SymbianNetworkThread.h
)
list(APPEND WebCore_LIBRARIES
    LibPSL::LibPSL
    "${SYMBIAN_BROTLI_DEC_LIBRARY}" "${SYMBIAN_BROTLI_COMMON_LIBRARY}"
    "${SYMBIAN_TLS_CLIENT_LIBRARY}"
    "${SYMBIAN_NGHTTP2_LIBRARY}"
    "${SYMBIAN_SDK_PREFIX}/proxies/bafl/bafl.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/commdb/commdb.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/esock/esock.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/insock/insock.dso"
)
set_source_files_properties(platform/network/symbian/SymbianHTTPPool.cpp platform/network/symbian/SymbianSocketChannel.cpp PROPERTIES
    SKIP_PRECOMPILE_HEADERS ON
    COMPILE_DEFINITIONS "NGHTTP2_STATICLIB")
set_source_files_properties(platform/network/symbian/SymbianNetworkNative.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${SYMBIAN_SDK_PREFIX}/include/native"
    SKIP_PRECOMPILE_HEADERS ON
    COMPILE_OPTIONS "-fexceptions;-fno-rtti"
    COMPILE_DEFINITIONS "__SUPPORT_CPP_EXCEPTIONS__;__LEAVE_EQUALS_THROW__")

list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    ${MBEDTLS_INCLUDE_DIR}
)

list(APPEND WebCore_LIBRARIES
    ${MBEDCRYPTO_LIBRARY}
)

# There is no resource bundle to read the icons of the media controls from.
file(GLOB _symbianMediaControlIcons CONFIGURE_DEPENDS
    "${WEBCORE_DIR}/Modules/modern-media-controls/images/adwaita/*.svg"
    "${WEBCORE_DIR}/Modules/modern-media-controls/images/adwaita/*.png")
set(_symbianMediaControlIconsHeader "${WebCore_DERIVED_SOURCES_DIR}/SymbianMediaControlIcons.h")
add_custom_command(
    OUTPUT "${_symbianMediaControlIconsHeader}"
    COMMAND ${PYTHON_EXECUTABLE} "${WEBCORE_DIR}/platform/symbian/make-media-control-icons.py"
        "${_symbianMediaControlIconsHeader}" ${_symbianMediaControlIcons}
    DEPENDS "${WEBCORE_DIR}/platform/symbian/make-media-control-icons.py" ${_symbianMediaControlIcons}
    VERBATIM
)
list(APPEND WebCore_SOURCES "${_symbianMediaControlIconsHeader}")

# Isolate native descriptors/leaves from WebCore's no-exceptions translation units.
list(APPEND WebCore_SOURCES platform/symbian/NetworkStateNotifierSymbianNative.cpp)
set_source_files_properties(platform/symbian/NetworkStateNotifierSymbianNative.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${SYMBIAN_SDK_PREFIX}/include/native"
    SKIP_PRECOMPILE_HEADERS ON
    COMPILE_OPTIONS "-fexceptions;-fno-rtti"
    COMPILE_DEFINITIONS "__SUPPORT_CPP_EXCEPTIONS__;__LEAVE_EQUALS_THROW__")
list(APPEND WebCore_LIBRARIES "${SYMBIAN_SDK_PREFIX}/proxies/connmon/connmon.dso")

# The phone's ICL JPEG decoder, on its own thread with its own scheduler.
list(APPEND WebCore_SOURCES platform/image-decoders/jpeg/JPEGSystemDecoderSymbianNative.cpp)
set_source_files_properties(platform/image-decoders/jpeg/JPEGSystemDecoderSymbianNative.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${SYMBIAN_SDK_PREFIX}/include/native"
    SKIP_PRECOMPILE_HEADERS ON
    COMPILE_OPTIONS "-fexceptions;-fno-rtti"
    COMPILE_DEFINITIONS "__SUPPORT_CPP_EXCEPTIONS__;__LEAVE_EQUALS_THROW__")
list(APPEND WebCore_LIBRARIES
    "${SYMBIAN_SDK_PREFIX}/proxies/imageconversion/imageconversion.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/fbscli/fbscli.dso"
    "${SYMBIAN_SDK_PREFIX}/proxies/efsrv/efsrv.dso")

# A real packed real-FFT backend; the complete audio destination is separate.
if (ENABLE_WEB_AUDIO)
    list(APPEND WebCore_SOURCES platform/audio/symbian/FFTFrameSymbian.cpp)
endif ()

# Native PCM utility objects and its scheduler belong to the audio render thread.
if (ENABLE_WEB_AUDIO)
    list(APPEND WebCore_SOURCES
        platform/audio/symbian/AudioDestinationSymbian.cpp
        platform/audio/symbian/AudioDestinationSymbianNative.cpp
    )
    set_source_files_properties(platform/audio/symbian/AudioDestinationSymbianNative.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${SYMBIAN_SDK_PREFIX}/include/native"
        SKIP_PRECOMPILE_HEADERS ON
        COMPILE_OPTIONS "-fexceptions;-fno-rtti"
        COMPILE_DEFINITIONS "__SUPPORT_CPP_EXCEPTIONS__;__LEAVE_EQUALS_THROW__")
    list(APPEND WebCore_LIBRARIES
        "${SYMBIAN_SDK_PREFIX}/proxies/mediaclientaudiostream/mediaclientaudiostream.dso"
        "${SYMBIAN_SDK_PREFIX}/proxies/euser/euser.dso"
    )
endif ()

# Decode supported in-memory WAVE and embed the existing HRTF resources.
# This does not enable WEB_AUDIO; the destination and policy backend are separate.
if (ENABLE_WEB_AUDIO)
    set(_symbianHRTFHeader "${WebCore_DERIVED_SOURCES_DIR}/AudioBusSymbianHRTFData.h")
    set(_symbianHRTFGenerator "${WEBCORE_DIR}/platform/audio/symbian/generate-symbian-hrtf.py")
    file(GLOB _symbianHRTFResponses "${WEBCORE_DIR}/platform/audio/resources/IRC_Composite_C_R0195_T*_P*.wav")
    add_custom_command(
        OUTPUT "${_symbianHRTFHeader}"
        COMMAND ${PYTHON_EXECUTABLE} "${_symbianHRTFGenerator}"
            "${WEBCORE_DIR}/platform/audio/resources" "${_symbianHRTFHeader}"
        DEPENDS "${_symbianHRTFGenerator}"
            "${WEBCORE_DIR}/platform/audio/resources/Composite.wav" ${_symbianHRTFResponses}
        VERBATIM
    )
    list(APPEND WebCore_SOURCES
        platform/audio/symbian/AudioFileReaderSymbian.cpp
        platform/audio/symbian/AudioBusSymbian.cpp
        "${_symbianHRTFHeader}"
    )
    set_source_files_properties(platform/audio/symbian/AudioBusSymbian.cpp PROPERTIES
        OBJECT_DEPENDS "${_symbianHRTFHeader}")
endif ()
