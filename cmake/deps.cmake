# Third-party dependencies, all pinned by version and SHA-256.

include(FetchContent)
include(ExternalProject)

# nlohmann/json 3.11.3 (MIT) - GlassOut JSON messages.
FetchContent_Declare(nlohmann_json
    URL      https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

# doctest 2.4.11 (MIT) - unit tests. Single header.
if(MSFS_DCDU_BUILD_TESTS)
    FetchContent_Declare(doctest_header
        URL      https://raw.githubusercontent.com/doctest/doctest/v2.4.11/doctest/doctest.h
        URL_HASH SHA256=44faa038e9c3f9728efbda143748d01124ea0a27f4bf78f35a15d8fab2e039fb
        DOWNLOAD_NO_EXTRACT TRUE)
    FetchContent_MakeAvailable(doctest_header)
    add_library(doctest INTERFACE)
    target_include_directories(doctest SYSTEM INTERFACE "${doctest_header_SOURCE_DIR}")
    # Use real <tuple> etc. instead of forward-declaring std templates (newer MSVC rejects it).
    target_compile_definitions(doctest INTERFACE DOCTEST_CONFIG_USE_STD_HEADERS)
endif()

# libjpeg-turbo 3.0.4 (BSD-style/IJG) - JPEG decode/encode via the TurboJPEG API.
# 3.x forbids add_subdirectory, so it is built as an ExternalProject.
# SIMD is off so results are identical on every machine (no NASM needed); frames are small.
set(TURBO_INSTALL_DIR "${CMAKE_BINARY_DIR}/turbo_install")
set(TURBO_LIB "${TURBO_INSTALL_DIR}/lib/turbojpeg-static.lib")
file(MAKE_DIRECTORY "${TURBO_INSTALL_DIR}/include")
ExternalProject_Add(libjpeg_turbo_ext
    URL      https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.0.4/libjpeg-turbo-3.0.4.tar.gz
    URL_HASH SHA256=99130559e7d62e8d695f2c0eaeef912c5828d5b84a0537dcb24c9678c9d5b76b
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    CMAKE_ARGS
        "-DCMAKE_INSTALL_PREFIX=${TURBO_INSTALL_DIR}"
        -DENABLE_SHARED=OFF
        -DENABLE_STATIC=ON
        -DWITH_TURBOJPEG=ON
        -DWITH_SIMD=OFF
        -DWITH_CRT_DLL=OFF
        -DCMAKE_BUILD_TYPE=Release
    BUILD_COMMAND   ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release
    INSTALL_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release --target install
    BUILD_BYPRODUCTS "${TURBO_LIB}")
add_library(turbojpeg STATIC IMPORTED GLOBAL)
set_target_properties(turbojpeg PROPERTIES
    IMPORTED_LOCATION "${TURBO_LIB}"
    INTERFACE_INCLUDE_DIRECTORIES "${TURBO_INSTALL_DIR}/include")
add_dependencies(turbojpeg libjpeg_turbo_ext)

# MSFS 2024 SimConnect SDK (optional). Without it the bridge builds with a null sim backend
# that only logs button presses. Point MSFS_SDK at the SDK root (the folder containing
# SimConnect SDK/include/SimConnect.h), or set the MSFS2024_SDK environment variable.
set(MSFS_SDK "$ENV{MSFS2024_SDK}" CACHE PATH "MSFS 2024 SDK root (optional)")
set(MSFS_DCDU_HAVE_SIMCONNECT OFF)
if(MSFS_SDK AND EXISTS "${MSFS_SDK}/SimConnect SDK/include/SimConnect.h")
    set(MSFS_DCDU_HAVE_SIMCONNECT ON)
    # Dynamic SimConnect: SimConnect.dll is copied next to msfs-dcdu.exe after the build.
    add_library(simconnect SHARED IMPORTED GLOBAL)
    set_target_properties(simconnect PROPERTIES
        IMPORTED_IMPLIB "${MSFS_SDK}/SimConnect SDK/lib/SimConnect.lib"
        IMPORTED_LOCATION "${MSFS_SDK}/SimConnect SDK/lib/SimConnect.dll"
        INTERFACE_INCLUDE_DIRECTORIES "${MSFS_SDK}/SimConnect SDK/include")
    message(STATUS "SimConnect: ${MSFS_SDK}")
else()
    message(STATUS "SimConnect: not found - building with the null sim backend")
endif()
