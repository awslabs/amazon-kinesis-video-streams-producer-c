cmake_minimum_required(VERSION 3.6.3)
set(CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/CMake;${CMAKE_MODULE_PATH}")
include(Utilities)
project(KinesisVideoProducerC VERSION 1.6.5 LANGUAGES C)

set(KINESIS_VIDEO_PRODUCER_C_MAJOR_VERSION 1)
set(KINESIS_VIDEO_PRODUCER_C_MINOR_VERSION 6)
set(KINESIS_VIDEO_PRODUCER_C_PATCH_VERSION 5)
set(KINESIS_VIDEO_PRODUCER_C_VERSION ${KINESIS_VIDEO_PRODUCER_C_MAJOR_VERSION}.${KINESIS_VIDEO_PRODUCER_C_MINOR_VERSION}.${KINESIS_VIDEO_PRODUCER_C_PATCH_VERSION})

include(GNUInstallDirs)


# User Flags
option(ADD_MUCLIBC "Add -muclibc c flag" OFF)
option(BUILD_STATIC "Static build" OFF)
option(BUILD_DEPENDENCIES "Whether or not to build depending libraries from source" ON)
option(USE_OPENSSL "Use openssl as crypto library" ON)
option(USE_MBEDTLS "Use mbedtls as crypto library" OFF)
option(USE_AWS_LC "Use AWS-LC as crypto library (OpenSSL 1.1.1 API compatible, post-quantum key exchange)" OFF)
option(USE_AWS_LC_FIPS "Use the AWS-LC-FIPS release line (FIPS 140-3 module). Implies USE_AWS_LC behavior. Linux only for static builds; requires Go." OFF)
option(USE_LEGACY_MBEDTLS "Deprecated: build mbedTLS 2.28 and libcurl 8.15.0 instead of mbedTLS 3.6 and libcurl 8.17.0" OFF)
if(USE_LEGACY_MBEDTLS)
  if(NOT USE_MBEDTLS)
    message(FATAL_ERROR "USE_LEGACY_MBEDTLS requires -DUSE_MBEDTLS=ON -DUSE_OPENSSL=OFF")
  endif()
  message(DEPRECATION "USE_LEGACY_MBEDTLS builds mbedTLS 2.28 (end-of-life) and libcurl 8.15.0. It is a migration aid and will be removed in a future release; move to mbedTLS 3.x.")
endif()
option(BUILD_COMMON_LWS "Whether or not to build ProducerC libwebsockets common library" OFF)
option(BUILD_COMMON_CURL "Whether or not to build ProducerC curl common library" ON)
option(BUILD_OPENSSL_PLATFORM "If buildng OpenSSL what is the target platform" OFF)
option(LOCAL_CRYPTO_BUILD "Use a pre-installed crypto library (OpenSSL or mbedTLS) instead of building it from source" OFF)
# Deprecated alias, kept so existing build scripts keep working.
if(LOCAL_OPENSSL_BUILD)
  message(DEPRECATION "LOCAL_OPENSSL_BUILD is deprecated, use LOCAL_CRYPTO_BUILD instead.")
  set(LOCAL_CRYPTO_BUILD ON)
endif()
option(CONSTRAINED_DEVICE "Change pthread stack size" OFF)
option(KVS_ENABLE_VERBOSE_LOGS "Enable ENTERS/LEAVES logs (at LOG_LEVEL_VERBOSE)" OFF)
option(PARALLEL_BUILD "Build dependencies with parallel flag" OFF)

# Dependency Flags
option(CURL_USE_FPIC "Compile libcurl with -fPIC flag" ON)

# Endpoint selection - mutually exclusive
option(AWS_KVS_USE_LEGACY_ENDPOINT_ONLY "Use only legacy IPv4-only endpoints (ignores env vars)" OFF)
option(AWS_KVS_USE_DUAL_STACK_ENDPOINT_ONLY "Use only dual-stack endpoints (ignores env vars)" OFF)

# DNS IP resolution modes - mutually exclusive
option(AWS_KVS_IPV4_ONLY "Use only IPv4 addresses from DNS (ignores env vars)" OFF)
option(AWS_KVS_IPV6_ONLY "Use only IPv6 addresses from DNS (ignores env vars)" OFF)
option(AWS_KVS_IPV4_AND_IPV6_ONLY "Use both IPv4 and IPv6 addresses from DNS (ignores env vars)" OFF)

# Developer Flags
option(BUILD_TEST "Build the testing tree." OFF)
option(CODE_COVERAGE "Enable coverage reporting" OFF)
option(COMPILER_WARNINGS "Enable all compiler warnings." OFF)
option(ADDRESS_SANITIZER "Build with AddressSanitizer." OFF)
option(MEMORY_SANITIZER "Build with MemorySanitizer." OFF)
option(THREAD_SANITIZER "Build with ThreadSanitizer." OFF)
option(UNDEFINED_BEHAVIOR_SANITIZER "Build with UndefinedBehaviorSanitizer." OFF)
option(ALIGNED_MEMORY_MODEL "Aligned memory model ONLY." OFF)
option(SET_SSL_CALLBACKS "Set SSL thread and lock callbacks." OFF)

# Dependency version overrides. Empty means "use the pinned tag" from
# CMake/Dependencies/lib*-CMakeLists.txt. Used by the weekly latest-dependency
# CI build to detect upstream breakage early; not intended for production builds.
set(AWS_LC_GIT_TAG "" CACHE STRING "Override the pinned AWS-LC git tag (empty = pinned)")
set(CURL_GIT_TAG "" CACHE STRING "Override the pinned libcurl git tag (empty = pinned)")

# Exactly one crypto backend must be selected. Checked here, before the
# dependency build, so the check also applies with -DBUILD_DEPENDENCIES=OFF.
set(SSL_OPTIONS USE_OPENSSL USE_MBEDTLS USE_AWS_LC USE_AWS_LC_FIPS)
count_true(ENABLED_SSL_OPTION_COUNT
  ${SSL_OPTIONS})
if(ENABLED_SSL_OPTION_COUNT GREATER "1")
  message(FATAL_ERROR "Only one of ${SSL_OPTIONS} can be enabled")
elseif(ENABLED_SSL_OPTION_COUNT EQUAL "0")
  message(FATAL_ERROR "No crypto library selected. Enable one of ${SSL_OPTIONS}")
endif()

set(TYPE_OF_LIB SHARED)
if (BUILD_STATIC)
  set(TYPE_OF_LIB STATIC)
endif()

set(CMAKE_MACOSX_RPATH TRUE)

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}" ABSOLUTE)

add_definitions(-DVERSION_STRING=\"${PROJECT_VERSION}\")

if(CONSTRAINED_DEVICE)
    add_definitions(-DCONSTRAINED_DEVICE)
endif()

if(NOT KINESIS_VIDEO_PRODUCER_C_SRC)
    if(DEFINED ENV{KINESIS_VIDEO_PRODUCER_C_SRC})
        set(KINESIS_VIDEO_PRODUCER_C_SRC $ENV{KINESIS_VIDEO_PRODUCER_C_SRC})
    else()
        set(KINESIS_VIDEO_PRODUCER_C_SRC "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()

message(STATUS "Kinesis Video Producer path is ${KINESIS_VIDEO_PRODUCER_C_SRC}")

if(NOT CMAKE_BUILD_TYPE)
    message(STATUS "Setting CMAKE_BUILD_TYPE to Release by default")
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Choose the type of build." FORCE)
endif()

# Validate mutually exclusive endpoint options
if(AWS_KVS_USE_LEGACY_ENDPOINT_ONLY AND AWS_KVS_USE_DUAL_STACK_ENDPOINT_ONLY)
    message(FATAL_ERROR "Cannot enable both AWS_KVS_USE_LEGACY_ENDPOINT_ONLY and AWS_KVS_USE_DUAL_STACK_ENDPOINT_ONLY at the same time.")
endif()

# Validate mutually exclusive IP resolution options
set(IPV4_ONLY_FLAG 0)
set(IPV6_ONLY_FLAG 0)
set(IPV4_AND_IPV6_FLAG 0)

if(AWS_KVS_IPV4_ONLY)
    set(IPV4_ONLY_FLAG 1)
endif()

if(AWS_KVS_IPV6_ONLY)
    set(IPV6_ONLY_FLAG 1)
endif()

if(AWS_KVS_IPV4_AND_IPV6_ONLY)
    set(IPV4_AND_IPV6_FLAG 1)
endif()

# Sum the enabled flags
math(EXPR IPV_OPTIONS_ENABLED_COUNT
        "${IPV4_ONLY_FLAG}+${IPV6_ONLY_FLAG}+${IPV4_AND_IPV6_FLAG}")

# Check for conflicts
if(IPV_OPTIONS_ENABLED_COUNT GREATER 1)
    message(FATAL_ERROR "Only one of AWS_KVS_IPV4_ONLY, AWS_KVS_IPV6_ONLY, or AWS_KVS_IPV4_AND_IPV6_ONLY can be enabled.")
endif()

# Translate the CMake flags to the pre-processor macros
if(AWS_KVS_IPV4_ONLY)
    add_definitions(-DAWS_KVS_IPV4_ONLY)
endif()

if(AWS_KVS_IPV6_ONLY)
    add_definitions(-DAWS_KVS_IPV6_ONLY)
endif()

if(AWS_KVS_IPV4_AND_IPV6_ONLY)
    add_definitions(-DAWS_KVS_IPV4_AND_IPV6_ONLY)
endif()

if(AWS_KVS_USE_LEGACY_ENDPOINT_ONLY)
    add_definitions(-DAWS_KVS_USE_LEGACY_ENDPOINT_ONLY)
endif()

if(AWS_KVS_USE_DUAL_STACK_ENDPOINT_ONLY)
    add_definitions(-DAWS_KVS_USE_DUAL_STACK_ENDPOINT_ONLY)
endif()

if (KVS_ENABLE_VERBOSE_LOGS)
    add_definitions(-DLOG_STREAMING)
    message(STATUS "Enabled ENTERS/LEAVES logs")
endif()

if(BUILD_DEPENDENCIES)
  if (NOT OPEN_SRC_INSTALL_PREFIX)
    set(OPEN_SRC_INSTALL_PREFIX ${CMAKE_CURRENT_SOURCE_DIR}/open-source)

    # Note: PKG_CONFIG_PATH is an environment variable. Should point to the
    # folder containing the .pc files
    # Needed for libcurl to find OpenSSL peer dependency
    set(ENV{PKG_CONFIG_PATH}
          "$ENV{PKG_CONFIG_PATH}:${OPEN_SRC_INSTALL_PREFIX}/lib/pkgconfig")
    set(CMAKE_PREFIX_PATH ${OPEN_SRC_INSTALL_PREFIX} ${CMAKE_PREFIX_PATH})
    message(STATUS "PKG_CONFIG_PATH: $ENV{PKG_CONFIG_PATH}")
  endif()

  if(NOT EXISTS ${OPEN_SRC_INSTALL_PREFIX})
    file(MAKE_DIRECTORY ${OPEN_SRC_INSTALL_PREFIX})
  endif()

  message(STATUS "Begin building dependencies.")

  if(NOT LOCAL_CRYPTO_BUILD)
    message(STATUS "Building crypto library from source")
    if(USE_OPENSSL)
      set(BUILD_ARGS -DBUILD_STATIC=${BUILD_STATIC}
                    -DBUILD_OPENSSL_PLATFORM=${BUILD_OPENSSL_PLATFORM})
      build_dependency(openssl ${BUILD_ARGS})
    elseif(USE_MBEDTLS)
      set(BUILD_ARGS -DBUILD_STATIC=${BUILD_STATIC} -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
                     -DUSE_LEGACY_MBEDTLS=${USE_LEGACY_MBEDTLS})
      build_dependency(mbedtls ${BUILD_ARGS})
    elseif(USE_AWS_LC OR USE_AWS_LC_FIPS)
      if(USE_AWS_LC_FIPS)
        if(NOT (UNIX AND NOT APPLE))
          message(WARNING "AWS-LC-FIPS static builds are only supported on Linux (the FIPS integrity machinery is ELF-specific). This build will likely fail on this platform.")
        endif()
        find_program(GO_EXECUTABLE go)
        if(NOT GO_EXECUTABLE)
          message(FATAL_ERROR "The AWS-LC-FIPS build requires the Go toolchain (delocate/inject_hash). Install Go or use USE_AWS_LC instead.")
        endif()
      endif()
      set(BUILD_ARGS -DBUILD_STATIC=${BUILD_STATIC} -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} -DUSE_AWS_LC_FIPS=${USE_AWS_LC_FIPS}
                    -DAWS_LC_GIT_TAG=${AWS_LC_GIT_TAG})
      build_dependency(awslc ${BUILD_ARGS})
    else()
      message(FATAL_ERROR "No crypto library selected.")
    endif()
  endif()

  if (BUILD_COMMON_LWS)
    set(BUILD_ARGS  -DBUILD_STATIC=${BUILD_STATIC}
                    -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
                    -DOPENSSL_DIR=${OPEN_SRC_INSTALL_PREFIX}
                    -DUSE_OPENSSL=${USE_OPENSSL}
                    -DUSE_MBEDTLS=${USE_MBEDTLS})
    build_dependency(websockets ${BUILD_ARGS})
  endif()

  if (BUILD_COMMON_CURL)
    set(BUILD_ARGS  -DBUILD_STATIC=${BUILD_STATIC}
                    -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
                    -DUSE_OPENSSL=${USE_OPENSSL}
                    -DUSE_MBEDTLS=${USE_MBEDTLS}
                    -DUSE_AWS_LC=${USE_AWS_LC}
                    -DUSE_AWS_LC_FIPS=${USE_AWS_LC_FIPS}
                    -DCURL_GIT_TAG=${CURL_GIT_TAG}
                    -DUSE_LEGACY_MBEDTLS=${USE_LEGACY_MBEDTLS}
                    -DCURL_USE_FPIC=${CURL_USE_FPIC})
    if(USE_MBEDTLS)
      # Hand curl the same mbedTLS the SDK links. Otherwise curl looks it up with
      # pkg-config and can pick up a different install.
      find_package(MbedTLS REQUIRED)
      list(APPEND BUILD_ARGS
                    -DMBEDTLS_INCLUDE_DIR=${MBEDTLS_INCLUDE_DIRS}
                    -DMBEDTLS_LIBRARY=${MBEDTLS_LIBRARY}
                    -DMBEDX509_LIBRARY=${MBEDX509_LIBRARY}
                    -DMBEDCRYPTO_LIBRARY=${MBEDCRYPTO_LIBRARY})
    endif()
    build_dependency(curl ${BUILD_ARGS})

  endif()

  if(BUILD_TEST)
    build_dependency(gtest)
  endif()

  message(STATUS "Finished building dependencies.")
endif()

find_package(PkgConfig REQUIRED)

############# Check system for kvspic #############

# Local development override: point to your local kvspic checkout
set(LOCAL_KVSPIC_PATH "" CACHE PATH "Path to local KVS PIC SDK (skips git fetch when set)")

if(LOCAL_KVSPIC_PATH)
  message(STATUS "Using LOCAL KVS PIC SDK at: ${LOCAL_KVSPIC_PATH}")
  if(NOT EXISTS ${LOCAL_KVSPIC_PATH}/CMakeLists.txt)
    message(FATAL_ERROR "LOCAL_KVSPIC_PATH does not contain a CMakeLists.txt: ${LOCAL_KVSPIC_PATH}")
  endif()
  add_subdirectory(${LOCAL_KVSPIC_PATH} ${CMAKE_CURRENT_BINARY_DIR}/kvspic-build)
  file(GLOB PIC_HEADERS "${pic_project_SOURCE_DIR}/src/*/include")
  include_directories("${PIC_HEADERS}")
else()
  pkg_check_modules(KVSPIC libkvspicUtils)
  if(KVSPIC_FOUND)
    set(OPEN_SRC_INCLUDE_DIRS ${OPEN_SRC_INCLUDE_DIRS} ${KVSPIC_INCLUDE_DIRS})
    link_directories(${KVSPIC_LIBRARY_DIRS})
  else()
    ############# fetch repos that we need do add_subdirectory ############
    # repos that we will build using add_subdirectory will be stored in this path
    set(DEPENDENCY_DOWNLOAD_PATH ${CMAKE_CURRENT_SOURCE_DIR}/dependency)
    set(BUILD_ARGS -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE})
    if (PIC_VERSION_OVERRIDE)
        set(BUILD_ARGS ${BUILD_ARGS} -DPIC_VERSION_OVERRIDE=${PIC_VERSION_OVERRIDE})
    endif()
    fetch_repo(kvspic ${BUILD_ARGS})
    add_subdirectory("${DEPENDENCY_DOWNLOAD_PATH}/libkvspic/kvspic-src")
    file(GLOB PIC_HEADERS "${pic_project_SOURCE_DIR}/src/*/include")
    include_directories("${PIC_HEADERS}")

    ############# fetch repos that we need do add_subdirectory done ############
  endif()
endif()

############# Check system for kvspic done #############

############# find dependent libraries ############

find_package(Threads)

set(OPEN_SRC_INCLUDE_DIRS ${LIBKVSPIC_INCLUDE_DIRS})

if(USE_OPENSSL OR USE_AWS_LC OR USE_AWS_LC_FIPS)
  # AWS-LC installs the same openssl/*.h headers and libssl/libcrypto names, so
  # CMake's FindOpenSSL module locates it as well.
  if(USE_AWS_LC OR USE_AWS_LC_FIPS)
    set(OPENSSL_ROOT_DIR ${OPEN_SRC_INSTALL_PREFIX})
  endif()
  find_package(OpenSSL)
  if(NOT OPENSSL_FOUND AND NOT BUILD_DEPENDENCIES)
    message(FATAL_ERROR "OpenSSL is not found. Make sure to export PKG_CONFIG_PATH to where OpenSSL's pc file is")
  endif()
  set(OPEN_SRC_INCLUDE_DIRS ${OPEN_SRC_INCLUDE_DIRS} ${OPENSSL_INCLUDE_DIR})
  if(USE_AWS_LC OR USE_AWS_LC_FIPS)
    # FindOpenSSL accepts any OpenSSL-compatible library (and falls back to system paths),
    # so make sure the headers found are really AWS-LC. Re-checked on every configure so a
    # corrected OPENSSL_ROOT_DIR / OPEN_SRC_INSTALL_PREFIX is picked up.
    include(CheckSymbolExists)
    unset(KVS_FOUND_AWS_LC CACHE)
    set(KVS_SAVED_REQUIRED_INCLUDES ${CMAKE_REQUIRED_INCLUDES})
    set(CMAKE_REQUIRED_INCLUDES ${OPENSSL_INCLUDE_DIR})
    check_symbol_exists(OPENSSL_IS_AWSLC "openssl/base.h" KVS_FOUND_AWS_LC)
    set(CMAKE_REQUIRED_INCLUDES ${KVS_SAVED_REQUIRED_INCLUDES})
    if(NOT KVS_FOUND_AWS_LC)
      set(KVS_WRONG_CRYPTO_LIBRARY ${OPENSSL_CRYPTO_LIBRARY})
      # Drop FindOpenSSL's cached results so the next configure re-searches with a corrected prefix
      unset(OPENSSL_INCLUDE_DIR CACHE)
      unset(OPENSSL_CRYPTO_LIBRARY CACHE)
      unset(OPENSSL_SSL_LIBRARY CACHE)
      message(FATAL_ERROR "USE_AWS_LC/USE_AWS_LC_FIPS is set, but the OpenSSL-compatible library found (${KVS_WRONG_CRYPTO_LIBRARY}) is not AWS-LC. "
                          "Build dependencies (-DBUILD_DEPENDENCIES=ON) or point OPEN_SRC_INSTALL_PREFIX at an AWS-LC install.")
    endif()
    message(STATUS "Crypto backend: AWS-LC at ${OPENSSL_CRYPTO_LIBRARY}")

    # The FIPS and non-FIPS AWS-LC release lines install identical headers and library
    # names, so the OPENSSL_IS_AWSLC check above cannot tell them apart, and
    # build_dependency() skips the AWS-LC build whenever the prefix already holds a
    # libssl. A USE_AWS_LC_FIPS configure over a prefix left by a USE_AWS_LC build (or the
    # reverse) would therefore link the other line silently. Tell them apart by the version
    # string the module embeds in libcrypto ("AWS-LC FIPS x.y.z" on the FIPS line,
    # "AWS-LC x.y.z" on mainline) and refuse the mismatch here. The same test runs in CI
    # as tst/scripts/check_crypto_backend.sh, and at run time as the FIPS_mode() check in
    # createCurlApiCallbacks().
    file(STRINGS "${OPENSSL_CRYPTO_LIBRARY}" KVS_AWS_LC_FIPS_VERSION_STRING
         REGEX "AWS-LC FIPS [0-9]+\\.[0-9]+\\.[0-9]+" LIMIT_COUNT 1)
    if(USE_AWS_LC_FIPS AND NOT KVS_AWS_LC_FIPS_VERSION_STRING)
      message(FATAL_ERROR "USE_AWS_LC_FIPS is set, but ${OPENSSL_CRYPTO_LIBRARY} is not the AWS-LC FIPS module "
                          "(no 'AWS-LC FIPS x.y.z' version string). It is most likely a non-FIPS AWS-LC left in "
                          "${OPEN_SRC_INSTALL_PREFIX} by an earlier USE_AWS_LC build. Remove that directory and "
                          "reconfigure.")
    elseif(NOT USE_AWS_LC_FIPS AND KVS_AWS_LC_FIPS_VERSION_STRING)
      message(FATAL_ERROR "USE_AWS_LC is set, but ${OPENSSL_CRYPTO_LIBRARY} is the AWS-LC FIPS module "
                          "(${KVS_AWS_LC_FIPS_VERSION_STRING}), most likely left in ${OPEN_SRC_INSTALL_PREFIX} by an "
                          "earlier USE_AWS_LC_FIPS build. Remove that directory and reconfigure; pass "
                          "USE_AWS_LC_FIPS=ON if the FIPS module is intended.")
    endif()
  endif()
elseif(USE_MBEDTLS)
  find_package(MbedTLS REQUIRED)
  set(OPEN_SRC_INCLUDE_DIRS ${OPEN_SRC_INCLUDE_DIRS} ${MBEDTLS_INCLUDE_DIRS})
else()
  message(FATAL_ERROR "No crypto library selected.")
endif()

if(BUILD_COMMON_CURL)
  if (WIN32)
    find_package(CURL REQUIRED)
    set(CURL_LIBRARIES CURL::libcurl)
  else()
    pkg_check_modules(CURL REQUIRED libcurl)

    if(USE_AWS_LC OR USE_AWS_LC_FIPS)
      # The AWS-LC backends hand curl's SSL_CTX and SSL objects to AWS-LC functions, so the
      # libcurl in use must itself be built against AWS-LC. The check above covers the crypto
      # headers only; with a prebuilt libcurl (-DBUILD_DEPENDENCIES=OFF, or a prefix whose
      # libcurl.pc is not on PKG_CONFIG_PATH) pkg-config can resolve a system libcurl built
      # against OpenSSL or LibreSSL. On Linux that build does not even reach the SDK's own
      # run-time check in kvsCurlSslCtxCallback(): both libraries export the same OpenSSL
      # symbol names into one process, curl's OpenSSL code binds to AWS-LC's functions, and
      # the process crashes inside curl_global_init(). So refuse the mismatch here.
      #
      # curl compiles the name of its TLS library into libcurl as the OSSL_PACKAGE string
      # ("AWS-LC", "OpenSSL", "LibreSSL", "BoringSSL"; lib/vtls/openssl.c) and reports it from
      # curl_version_info()->ssl_version. Read it from the library file, the way the FIPS
      # check above reads the AWS-LC version string from libcrypto.
      find_library(KVS_CURL_LIBRARY_FILE NAMES curl libcurl
                   HINTS ${CURL_LIBRARY_DIRS} ${CURL_STATIC_LIBRARY_DIRS}
                   NO_DEFAULT_PATH)
      if(NOT KVS_CURL_LIBRARY_FILE)
        find_library(KVS_CURL_LIBRARY_FILE NAMES curl libcurl)
      endif()
      if(KVS_CURL_LIBRARY_FILE)
        file(STRINGS "${KVS_CURL_LIBRARY_FILE}" KVS_CURL_TLS_PACKAGE
             REGEX "^(AWS-LC|OpenSSL|LibreSSL|BoringSSL|GnuTLS|mbedTLS|wolfSSL|Schannel|SecureTransport)$"
             LIMIT_COUNT 1)
        if(NOT KVS_CURL_TLS_PACKAGE STREQUAL "AWS-LC")
          set(KVS_WRONG_CURL_LIBRARY ${KVS_CURL_LIBRARY_FILE})
          if(KVS_CURL_TLS_PACKAGE)
            set(KVS_WRONG_CURL_REASON "is built against ${KVS_CURL_TLS_PACKAGE}, not AWS-LC")
          else()
            # A stub with no embedded strings, such as macOS's dyld-shared-cache libcurl
            set(KVS_WRONG_CURL_REASON "does not identify AWS-LC as its TLS library")
          endif()
          # Drop the cached results so the next configure re-searches with a corrected
          # PKG_CONFIG_PATH. pkg_check_modules() caches its answer and is skipped on a re-run,
          # so its entries must go too, not only the library path found from them.
          unset(KVS_CURL_LIBRARY_FILE CACHE)
          unset(__pkg_config_checked_CURL CACHE)
          unset(CURL_FOUND CACHE)
          unset(CURL_LIBRARY_DIRS CACHE)
          unset(CURL_STATIC_LIBRARY_DIRS CACHE)
          unset(pkgcfg_lib_CURL_curl CACHE)
          message(FATAL_ERROR "USE_AWS_LC/USE_AWS_LC_FIPS is set, but the libcurl found (${KVS_WRONG_CURL_LIBRARY}) "
                              "${KVS_WRONG_CURL_REASON}. Build libcurl against the same AWS-LC as the SDK "
                              "(-DBUILD_DEPENDENCIES=ON does this), or put that libcurl's pkgconfig directory on "
                              "PKG_CONFIG_PATH.")
        endif()
        message(STATUS "libcurl TLS library: ${KVS_CURL_TLS_PACKAGE} (${KVS_CURL_LIBRARY_FILE})")
      else()
        message(WARNING "Could not locate the libcurl library file to confirm it is built against AWS-LC; "
                        "a libcurl built against another TLS library crashes at run time with the AWS-LC backends.")
      endif()
    endif()
  endif()

  set(OPEN_SRC_INCLUDE_DIRS ${OPEN_SRC_INCLUDE_DIRS} ${CURL_INCLUDE_DIRS})
  link_directories(${CURL_LIBRARY_DIRS})
endif()

if (BUILD_COMMON_LWS)
  if (WIN32)
    find_package(LIBWEBSOCKETS REQUIRED PATHS ${OPEN_SRC_INSTALL_PREFIX})
  else()
    pkg_check_modules(LIBWEBSOCKETS REQUIRED libwebsockets)
  endif()

  set(OPEN_SRC_INCLUDE_DIRS ${OPEN_SRC_INCLUDE_DIRS} ${LIBWEBSOCKETS_INCLUDE_DIRS})
  link_directories(${LIBWEBSOCKETS_LIBRARY_DIRS})
endif()

############# find dependent libraries end ############

if(CMAKE_SIZEOF_VOID_P STREQUAL 4)
    message(STATUS "Bitness 32 bits")
    set(KINESIS_VIDEO_BUILD_BITNESS "x86")
    set(KINESIS_VIDEO_BUILD_BITNESS_TYPE "Win32")
    set(KINESIS_VIDEO_BUILD_BITNESS_NAME "x86")
elseif(CMAKE_SIZEOF_VOID_P STREQUAL 8)
    message(STATUS "Bitness 64 bits")
    set(KINESIS_VIDEO_BUILD_BITNESS "x64")
    set(KINESIS_VIDEO_BUILD_BITNESS_TYPE "x64")
    set(KINESIS_VIDEO_BUILD_BITNESS_NAME "x86_64")
else()
    message(FATAL_ERROR "Unknown bitness")
endif()

if(${CMAKE_C_COMPILER_ID} MATCHES "GNU|Clang")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")

    if(ADD_MUCLIBC)
      set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -muclibc")
    endif()

    if(CODE_COVERAGE)
      set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O0 -g -fprofile-arcs -ftest-coverage")
      set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --coverage")
    endif()
    function(enableSanitizer SANITIZER)
        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O0 -g -fsanitize=${SANITIZER} -fno-omit-frame-pointer" PARENT_SCOPE)
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O0 -g -fsanitize=${SANITIZER} -fno-omit-frame-pointer -fno-optimize-sibling-calls" PARENT_SCOPE)
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -fsanitize=${SANITIZER}" PARENT_SCOPE)
    endfunction()
    if(ADDRESS_SANITIZER)
        enableSanitizer("address")
    endif()
    if(MEMORY_SANITIZER)
        enableSanitizer("memory")
    endif()
    if(THREAD_SANITIZER)
        enableSanitizer("thread")
    endif()
    if(UNDEFINED_BEHAVIOR_SANITIZER)
        enableSanitizer("undefined")
    endif()
endif()

if(MSVC)
  add_definitions(-D_CRT_SECURE_NO_WARNINGS -D_CRT_NONSTDC_NO_WARNINGS -D_SILENCE_TR1_NAMESPACE_DEPRECATION_WARNING)
endif()

file(GLOB KVS_COMMON_SOURCE_FILES_BASE "src/source/Common/*.c")
file(GLOB KVS_COMMON_SOURCE_FILES_LWS "src/source/Common/Lws/*.c")
file(GLOB KVS_COMMON_SOURCE_FILES_CURL "src/source/Common/Curl/*.c")
file(GLOB PRODUCER_C_SOURCE_FILES "src/source/*.c")

include_directories(${KINESIS_VIDEO_PRODUCER_C_SRC}/src/include)
include_directories(${OPEN_SRC_INCLUDE_DIRS})

if(ALIGNED_MEMORY_MODEL)
    add_definitions(-DALIGNED_MEMORY_MODEL)
endif()

if(SET_SSL_CALLBACKS)
    add_definitions(-DSET_SSL_CALLBACKS)
endif()


# use openssl by default
set(CPRODUCER_COMMON_TLS_OPTION KVS_USE_OPENSSL)

set(PRODUCER_CRYPTO_LIBRARY
        OpenSSL::Crypto
        OpenSSL::SSL)
if (USE_MBEDTLS)
    set(CPRODUCER_COMMON_TLS_OPTION KVS_USE_MBEDTLS)
    set(PRODUCER_CRYPTO_LIBRARY
            MbedTLS
            MbedCrypto)
elseif (USE_AWS_LC OR USE_AWS_LC_FIPS)
    # Same link targets as OpenSSL (FindOpenSSL resolves them to AWS-LC's libs).
    # The FIPS variant shares the KVS_USE_AWS_LC code path (identical API) and adds
    # KVS_USE_AWS_LC_FIPS, which selects the FIPS TLS group list (CurlCall.h) and lets
    # the tests assert the FIPS module is active.
    set(CPRODUCER_COMMON_TLS_OPTION KVS_USE_AWS_LC)
    if(USE_AWS_LC_FIPS)
        list(APPEND CPRODUCER_COMMON_TLS_OPTION KVS_USE_AWS_LC_FIPS)
    endif()
endif()

install(
  DIRECTORY ${KINESIS_VIDEO_PRODUCER_C_SRC}/src/include
  DESTINATION .)

if(BUILD_COMMON_LWS)
    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/libkvsCommonLws.pc.cmake"
      "${CMAKE_CURRENT_BINARY_DIR}/libkvsCommonLws.pc" @ONLY)

    if (WIN32)
      add_library(kvsCommonLws STATIC ${KVS_COMMON_SOURCE_FILES_BASE} ${KVS_COMMON_SOURCE_FILES_LWS})
    else()
      add_library(kvsCommonLws ${TYPE_OF_LIB} ${KVS_COMMON_SOURCE_FILES_BASE} ${KVS_COMMON_SOURCE_FILES_LWS})
    endif()
    target_compile_definitions(kvsCommonLws PRIVATE KVS_BUILD_WITH_LWS ${CPRODUCER_COMMON_TLS_OPTION})
    if(NOT BUILD_STATIC)
      set_target_properties(kvsCommonLws PROPERTIES VERSION ${KINESIS_VIDEO_PRODUCER_C_VERSION} SOVERSION ${KINESIS_VIDEO_PRODUCER_C_MAJOR_VERSION})
    endif()
    target_link_libraries(kvsCommonLws
            ${PRODUCER_CRYPTO_LIBRARY}
            ${OPENSSL_CRYPTO_LIBRARY}
            ${OPENSSL_SSL_LIBRARY}
            ${LIBWEBSOCKETS_LIBRARIES}
            kvspicUtils)

    install(
      TARGETS kvsCommonLws
      ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(
      FILES ${CMAKE_CURRENT_BINARY_DIR}/libkvsCommonLws.pc
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
endif()

if(BUILD_COMMON_CURL)
    # producer only uses curl right now
    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/libkvsCommonCurl.pc.cmake"
      "${CMAKE_CURRENT_BINARY_DIR}/libkvsCommonCurl.pc" @ONLY)

    if(BUILD_STATIC)
      # Curl will enable ZLIB as part of its build if it finds
      # the package. We need to therefore link it for static builds. 
      find_package(ZLIB)
      if(ZLIB_FOUND)
        list(APPEND CURL_LIBRARIES z)
      endif()
      # Static libcurl needs its private link dependencies too. On macOS,
      # curl >= 8.x pulls in SystemConfiguration/CoreFoundation for proxy
      # discovery (listed in libcurl.pc Libs.private, which pkg_check_modules
      # splits awkwardly for -framework pairs, so add them explicitly).
      if(APPLE)
        list(APPEND CURL_LIBRARIES "-framework SystemConfiguration" "-framework CoreFoundation" "-framework CoreServices")
      elseif(CURL_STATIC_LIBRARIES AND (USE_AWS_LC OR USE_AWS_LC_FIPS))
        # AWS-LC backends only: the bundled libcurl's Libs.private are all built here. A system
        # libcurl.pc can list private libraries (nghttp2, krb5, ldap, ...) that are not installed,
        # and the other backends never needed them to link.
        list(APPEND CURL_LIBRARIES ${CURL_STATIC_LIBRARIES})
      endif()
    endif()

    if (WIN32)
      add_library(kvsCommonCurl STATIC ${KVS_COMMON_SOURCE_FILES_BASE} ${KVS_COMMON_SOURCE_FILES_CURL})
    else()
      add_library(kvsCommonCurl ${TYPE_OF_LIB} ${KVS_COMMON_SOURCE_FILES_BASE} ${KVS_COMMON_SOURCE_FILES_CURL})
    endif()
    target_compile_definitions(kvsCommonCurl PRIVATE KVS_BUILD_WITH_CURL ${CPRODUCER_COMMON_TLS_OPTION})
    if(NOT BUILD_STATIC)
      set_target_properties(kvsCommonCurl PROPERTIES VERSION ${KINESIS_VIDEO_PRODUCER_C_VERSION} SOVERSION ${KINESIS_VIDEO_PRODUCER_C_MAJOR_VERSION})
    endif()
    target_link_libraries(kvsCommonCurl
            kvspicUtils
            ${CURL_LIBRARIES}
            ${PRODUCER_CRYPTO_LIBRARY})

    install(
      TARGETS kvsCommonCurl
      ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(
      FILES ${CMAKE_CURRENT_BINARY_DIR}/libkvsCommonCurl.pc
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/libcproducer.pc.cmake"
      "${CMAKE_CURRENT_BINARY_DIR}/libcproducer.pc" @ONLY)

    if (WIN32)
      add_library(cproducer STATIC ${PRODUCER_C_SOURCE_FILES})
    else()
      add_library(cproducer ${TYPE_OF_LIB} ${PRODUCER_C_SOURCE_FILES})
    endif()
    if(NOT BUILD_STATIC)
      set_target_properties(cproducer PROPERTIES VERSION ${KINESIS_VIDEO_PRODUCER_C_VERSION} SOVERSION ${KINESIS_VIDEO_PRODUCER_C_MAJOR_VERSION})
    endif()
    target_link_libraries(cproducer PUBLIC kvsCommonCurl kvspic)
    # cproducer's own sources (Response.c) also branch on the crypto backend
    # (e.g. the TLS key exchange groups callback), so it needs the same TLS define.
    target_compile_definitions(cproducer PRIVATE ${CPRODUCER_COMMON_TLS_OPTION})

    install(
      TARGETS cproducer
      ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(
      FILES ${CMAKE_CURRENT_BINARY_DIR}/libcproducer.pc
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

    add_executable(kvsVideoOnlyRealtimeStreamingSample ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/KvsVideoOnlyRealtimeStreamingSample.c ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/Common.c)
    target_link_libraries(kvsVideoOnlyRealtimeStreamingSample cproducer)

    add_executable(kvsVideoOnlyOfflineStreamingSample ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/KvsVideoOnlyOfflineStreamingSample.c ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/Common.c)
    target_link_libraries(kvsVideoOnlyOfflineStreamingSample cproducer)

    add_executable(kvsAudioVideoStreamingSample ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/KvsAudioVideoStreamingSample.c ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/Common.c)
    target_link_libraries(kvsAudioVideoStreamingSample cproducer)

    add_executable(kvsAudioOnlyStreamingSample ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/KvsAudioOnlyStreamingSample.c ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/Common.c)
    target_link_libraries(kvsAudioOnlyStreamingSample cproducer)

    if(USE_AWS_LC OR USE_AWS_LC_FIPS)
      # Post-quantum key exchange probe / silent-fallback regression check
      add_executable(kvsTlsKeyExchangeProbe ${KINESIS_VIDEO_PRODUCER_C_SRC}/samples/KvsTlsKeyExchangeProbe.c)
      target_link_libraries(kvsTlsKeyExchangeProbe kvsCommonCurl)
    endif()

    if (BUILD_TEST)
        add_subdirectory(tst)
    endif()
endif()
