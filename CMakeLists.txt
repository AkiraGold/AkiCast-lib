cmake_minimum_required(VERSION 3.19)
project(akicast VERSION 0.1.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AKICAST_BUILD_TOOLS "Build CLI tools" ON)
option(AKICAST_BUILD_SHARED "Build shared library" OFF)
option(AKICAST_BUILD_TESTS "Build smoke tests" ON)

list(APPEND CMAKE_PREFIX_PATH
    /opt/homebrew/opt/openssl@3
    /usr/local/opt/openssl@3
)
find_package(OpenSSL REQUIRED)

if(AKICAST_BUILD_SHARED)
    set(AKICAST_LIB_TYPE SHARED)
else()
    set(AKICAST_LIB_TYPE STATIC)
endif()

add_library(akicast ${AKICAST_LIB_TYPE}
    src/akicast.cpp
    src/context.cpp
    src/net/socket.cpp
    src/net/ifaces.cpp
    src/discovery/dns.cpp
    src/discovery/discover.cpp
    src/crypto/ed25519.cpp
    src/crypto/x25519.cpp
    src/homekit/atvauthenticator.cpp
    src/homekit/util.cpp
    src/homekit/number.cpp
    src/homekit/tlv.cpp
    src/homekit/encryption.cpp
    src/homekit/credentials.cpp
    src/homekit/srp.cpp
    src/homekit/bplist.cpp
    src/airplay/client.cpp
)
add_library(akicast::akicast ALIAS akicast)

target_include_directories(akicast
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

find_package(Threads REQUIRED)
target_link_libraries(akicast PUBLIC OpenSSL::SSL OpenSSL::Crypto Threads::Threads)

if(WIN32)
    target_link_libraries(akicast PRIVATE ws2_32 winmm iphlpapi avrt)
endif()

if(AKICAST_BUILD_SHARED)
    target_compile_definitions(akicast PRIVATE AKICAST_BUILD_SHARED AKICAST_EXPORTS)
    target_compile_definitions(akicast PUBLIC AKICAST_BUILD_SHARED)
endif()

if(MSVC)
    target_compile_options(akicast PRIVATE /W4)
else()
    target_compile_options(akicast PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(AKICAST_BUILD_TOOLS)
    add_executable(akicast_sine tools/sine_cli.cpp)
    target_link_libraries(akicast_sine PRIVATE akicast::akicast)

    add_executable(akicast_discover tools/discover_cli.cpp)
    target_link_libraries(akicast_discover PRIVATE akicast::akicast)
    if(UNIX AND NOT APPLE)
        target_link_libraries(akicast_sine PRIVATE m)
    endif()
endif()

if(AKICAST_BUILD_TESTS)
    add_executable(akicast_crypto_smoke tests/crypto_homekit_smoke.cpp)
    target_include_directories(akicast_crypto_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_crypto_smoke PRIVATE akicast::akicast)

    add_executable(akicast_dns_test tests/dns_parse_test.cpp)
    target_include_directories(akicast_dns_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_dns_test PRIVATE akicast::akicast)

    add_executable(akicast_volume_test tests/volume_test.cpp)
    target_include_directories(akicast_volume_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_volume_test PRIVATE akicast::akicast)

    add_executable(akicast_pcm_ring_test tests/pcm_ring_test.cpp)
    target_include_directories(akicast_pcm_ring_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_pcm_ring_test PRIVATE akicast::akicast)

    add_executable(akicast_pcm_resampler_test tests/pcm_resampler_test.cpp)
    target_include_directories(akicast_pcm_resampler_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_pcm_resampler_test PRIVATE akicast::akicast)

    add_executable(akicast_drift_slip_test tests/drift_slip_test.cpp)
    target_include_directories(akicast_drift_slip_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_drift_slip_test PRIVATE akicast::akicast)
    add_executable(akicast_alac_test tests/alac_test.cpp)
    target_include_directories(akicast_alac_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_alac_test PRIVATE akicast::akicast)

    add_executable(akicast_bplist_test tests/bplist_extract_test.cpp)
    target_include_directories(akicast_bplist_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(akicast_bplist_test PRIVATE akicast::akicast)
endif()

install(TARGETS akicast
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin
)
install(FILES include/akicast.h DESTINATION include)
