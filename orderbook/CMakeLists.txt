cmake_minimum_required(VERSION 3.16)
project(HFTOrderBook CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Aggressive optimization flags — same as HFT production builds
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -DNDEBUG -fno-exceptions")
# -O3          : maximum optimization
# -march=native: use all CPU features available on this machine (AVX, SSE4 etc)
# -DNDEBUG     : disable asserts in release
# -fno-exceptions: disable exception handling overhead

set(CMAKE_CXX_FLAGS_DEBUG "-O0 -g -fsanitize=address,undefined")
# -fsanitize=address   : detect buffer overflows, use-after-free
# -fsanitize=undefined : detect UB (signed overflow, null deref etc)

# Default to Release for benchmarking
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# OrderBook library
add_library(orderbook_lib
    src/OrderBook.cpp
)
target_include_directories(orderbook_lib PUBLIC include)

# Main executable
add_executable(orderbook src/main.cpp)
target_link_libraries(orderbook PRIVATE orderbook_lib)
