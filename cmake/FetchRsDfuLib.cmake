# Fetch rs_dfu C++ library for Companion
cmake_minimum_required(VERSION 3.14)

include(FetchContent)

# Determine platform and architecture
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(RS_DFU_PLATFORM "unknown-linux-gnu")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(RS_DFU_PLATFORM "apple-darwin")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(RS_DFU_PLATFORM "pc-windows-msvc")
else()
  message(FATAL_ERROR "Unsupported platform: ${CMAKE_SYSTEM_NAME}")
endif()

if(APPLE)
  set(RS_DFU_ARCH "universal")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64")
  set(RS_DFU_ARCH "x86_64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
  set(RS_DFU_ARCH "aarch64")
else()
  message(FATAL_ERROR "Unsupported architecture: ${CMAKE_SYSTEM_PROCESSOR}")
endif()

# Keep the asset URLs and digests together when updating this release.
set(RS_DFU_VERSION v0.7.4)
if(APPLE)
  set(RS_DFU_ASSET_ID 801128206)
  set(RS_DFU_SHA256 7cd05b1efa6cdf29d1fb7fe18c3c39d0c251e065fb944a011929fb43a2988288)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  if(RS_DFU_ARCH STREQUAL "x86_64")
    set(RS_DFU_ASSET_ID 801128224)
    set(RS_DFU_SHA256 c8ac6c8eed87ff476d9cdb4e2bb570bfadca25e4c89105335a88151fa7059588)
  else()
    set(RS_DFU_ASSET_ID 801128210)
    set(RS_DFU_SHA256 64c4392fc4c3f3e45b6e42e55fcd203b463460e900335d354e9a30d7cbaa2712)
  endif()
else()
  if(RS_DFU_ARCH STREQUAL "x86_64")
    set(RS_DFU_ASSET_ID 801128207)
    set(RS_DFU_SHA256 094ff9ccfef8a5ec810d635af15b73f8d4870e7c89faa1df1443cc5b12c2d179)
  else()
    set(RS_DFU_ASSET_ID 801128223)
    set(RS_DFU_SHA256 8d997bffd4cc0675f7aa7b4078d959638dc70ef7097cd3b4ce02f6c936e101e9)
  endif()
endif()

set(RS_DFU_FILENAME "rs_dfu-${RS_DFU_ARCH}-${RS_DFU_PLATFORM}.tar.gz")
set(RS_DFU_URL "https://github.com/EdgeTX/rs-dfu/releases/download/${RS_DFU_VERSION}/${RS_DFU_FILENAME}")
set(RS_DFU_API_URL "https://api.github.com/repos/EdgeTX/rs-dfu/releases/assets/${RS_DFU_ASSET_ID}")

FetchContent_Declare(
  RsDfu
  URL "${RS_DFU_URL}" "${RS_DFU_API_URL}"
  DOWNLOAD_NAME "${RS_DFU_FILENAME}"
  URL_HASH "SHA256=${RS_DFU_SHA256}"
  HTTP_HEADER "Accept: application/octet-stream"
  DOWNLOAD_EXTRACT_TIMESTAMP true
  FIND_PACKAGE_ARGS
)

FetchContent_MakeAvailable(RsDfu)

set(rs_dfu_DIR "${rsdfu_SOURCE_DIR}/cmake")

message("Fetched rsdfu source code from Github: ${rsdfu_SOURCE_DIR}")
