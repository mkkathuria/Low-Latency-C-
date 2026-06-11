cmake_minimum_required(VERSION 3.16)
project(mpmc_queue CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Release build with full optimisation — lock-free code must be benchmarked
# with optimisations on; debug builds can hide or amplify false behaviour.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(mpmc_queue main.cpp)

target_compile_options(mpmc_queue PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O2 -march=native -Wall -Wextra>
  $<$<CXX_COMPILER_ID:MSVC>:/O2 /W4>
)

find_package(Threads REQUIRED)
target_link_libraries(mpmc_queue PRIVATE Threads::Threads)
