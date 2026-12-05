cmake_minimum_required(VERSION 3.22)
project(odin4_studio LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")

if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_compile_definitions(_FILE_OFFSET_BITS=64 _LARGEFILE64_SOURCE)
endif()

option(ODIN4_STATIC_STDLIB "Link libstdc++ and libgcc statically" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED libusb-1.0)
pkg_check_modules(GTK3 REQUIRED gtk+-3.0)

set(ODIN4_DIR "${CMAKE_SOURCE_DIR}/vendor/odin4")

if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND EXISTS "${CMAKE_SOURCE_DIR}/build/deps/lib/libcryptopp.a")
    set(CRYPTOPP_INC "${CMAKE_SOURCE_DIR}/build/deps/include")
    set(CRYPTOPP_LIB "${CMAKE_SOURCE_DIR}/build/deps/lib/libcryptopp.a")
elseif(CMAKE_SIZEOF_VOID_P EQUAL 4 AND EXISTS "${CMAKE_SOURCE_DIR}/build/deps-i686/lib/libcryptopp.a")
    set(CRYPTOPP_INC "${CMAKE_SOURCE_DIR}/build/deps-i686/include")
    set(CRYPTOPP_LIB "${CMAKE_SOURCE_DIR}/build/deps-i686/lib/libcryptopp.a")
else()
    find_path(CRYPTOPP_INC NAMES cryptopp/md5.h PATHS /usr/include /usr/local/include)
    find_library(CRYPTOPP_LIB NAMES libcryptopp.a cryptopp PATHS /usr/lib/i386-linux-gnu /usr/lib/x86_64-linux-gnu /usr/lib /usr/lib64 /usr/local/lib)
endif()

if(NOT CRYPTOPP_INC OR NOT CRYPTOPP_LIB)
    message(FATAL_ERROR "Crypto++ headers or library not found")
endif()

add_library(lz4_lib STATIC
    ${ODIN4_DIR}/lib/lz4/lz4.c
    ${ODIN4_DIR}/lib/lz4/lz4hc.c
    ${ODIN4_DIR}/lib/lz4/lz4frame.c
    ${ODIN4_DIR}/lib/lz4/xxhash.c
)
target_include_directories(lz4_lib PUBLIC ${ODIN4_DIR}/lib/lz4)

add_library(odin4_core STATIC
    ${ODIN4_DIR}/src/odin4.cpp
    ${ODIN4_DIR}/src/core/logger.cpp
    ${ODIN4_DIR}/src/usb/usb_device.cpp
    ${ODIN4_DIR}/src/usb/odin_protocol.cpp
    ${ODIN4_DIR}/src/firmware/firmware_package.cpp
)
target_include_directories(odin4_core PUBLIC
    ${ODIN4_DIR}/include
    ${ODIN4_DIR}/src
    ${LIBUSB_INCLUDE_DIRS}
)
target_include_directories(odin4_core PRIVATE ${CRYPTOPP_INC})
target_link_libraries(odin4_core PUBLIC ${CRYPTOPP_LIB} ${LIBUSB_LIBRARIES} lz4_lib pthread)
target_compile_options(odin4_core PRIVATE -Wall -Wextra -Wno-cast-function-type)

add_executable(odin4 ${ODIN4_DIR}/src/cli/main.cpp)
target_link_libraries(odin4 PRIVATE odin4_core)
target_compile_options(odin4 PRIVATE -Wall -Wextra -fstack-protector-strong)

add_executable(odin4_tests
    ${ODIN4_DIR}/tests/main.cpp
    ${ODIN4_DIR}/tests/test_framework.h
    ${ODIN4_DIR}/tests/test_thor_protocol.cpp
    ${ODIN4_DIR}/tests/test_odin_types.cpp
    ${ODIN4_DIR}/tests/test_logger.cpp
    ${ODIN4_DIR}/tests/test_tar_md5_trailer.cpp
)
target_include_directories(odin4_tests PRIVATE ${ODIN4_DIR}/include ${ODIN4_DIR}/src)
target_link_libraries(odin4_tests PRIVATE pthread)
target_compile_options(odin4_tests PRIVATE -Wall -Wextra -Wno-cast-function-type)

add_executable(odin4-studio
    src/main.cpp
    src/engine_bridge.cpp
    src/icon_draw.cpp
    src/styles.cpp
    src/app_window.cpp
)
target_include_directories(odin4-studio PRIVATE
    src
    ${GTK3_INCLUDE_DIRS}
    ${LIBUSB_INCLUDE_DIRS}
)
target_link_libraries(odin4-studio PRIVATE
    odin4_core
    ${GTK3_LIBRARIES}
)
target_compile_options(odin4-studio PRIVATE -Wall -Wextra -Wno-cast-function-type -fstack-protector-strong)
set_target_properties(odin4-studio PROPERTIES
    BUILD_RPATH "$ORIGIN/../lib"
    INSTALL_RPATH "$ORIGIN/../lib"
)

if(ODIN4_STATIC_STDLIB)
    target_link_options(odin4 PRIVATE -static-libgcc -static-libstdc++)
    target_link_options(odin4-studio PRIVATE -static-libgcc -static-libstdc++)
endif()
