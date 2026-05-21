cmake_minimum_required(VERSION 3.16)
project(pingais LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Ping Pong Tracking System -- build configuration
#
#   Dependencies:
#     * OpenCV 4 (apt: libopencv-dev)        -- linked via find_package
#     * OpenSSL  (apt: libssl-dev)           -- HTTPS for Slack webhook posts
#     * cpp-httplib (header-only)            -- vendored in third_party/
#     * a threading library (pthread)        -- linked via Threads::Threads
# ---------------------------------------------------------------------------

# --- Language standard -----------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to an optimised build -- this project is performance-critical.
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# --- Dependencies ----------------------------------------------------------
find_package(OpenCV REQUIRED)
find_package(Threads REQUIRED)   # provides Threads::Threads (-pthread)
find_package(OpenSSL REQUIRED)   # needed for HTTPS posts to the Slack webhook

# --- Executable ------------------------------------------------------------
add_executable(pingais
    main.cpp
    src/BallTracker.cpp
    src/StatsEngine.cpp
    src/WebServer.cpp
    src/SlackNotifier.cpp
)

target_include_directories(pingais PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party   # cpp-httplib single header
    ${OpenCV_INCLUDE_DIRS}
)

# Compile cpp-httplib with TLS support so the Slack webhook (https://) works.
target_compile_definitions(pingais PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)

# Threads::Threads pulls in pthread, which both std::thread and cpp-httplib
# need for the web server / networking.
target_link_libraries(pingais PRIVATE
    ${OpenCV_LIBS}
    Threads::Threads
    OpenSSL::SSL
    OpenSSL::Crypto
)

# --- Optimisation ----------------------------------------------------------
target_compile_options(pingais PRIVATE -O3 -Wall -Wextra)

# Raspberry Pi 4 / ARM tuning: the Pi 4 uses a Cortex-A72, and -mcpu enables
# its NEON SIMD units plus a tuned instruction scheduler. The flag is probed
# first so an x86 desktop build (e.g. for development) is unaffected.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|armv7|armv8|arm")
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-mcpu=cortex-a72" PINGAIS_HAS_CORTEX_A72)
    if(PINGAIS_HAS_CORTEX_A72)
        target_compile_options(pingais PRIVATE -mcpu=cortex-a72)
        message(STATUS "pingais: ARM detected -- building with -mcpu=cortex-a72")
    endif()
endif()
