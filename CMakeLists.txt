cmake_minimum_required(VERSION 3.15)
project(cpu_pipeline_simulator CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(sim
    src/main.cpp
    src/instruction.cpp
    src/cache.cpp
    src/reference.cpp
    src/pipeline.cpp
    src/simulator.cpp
)

target_include_directories(sim PRIVATE src)

if(MSVC)
    target_compile_options(sim PRIVATE /W4)
else()
    target_compile_options(sim PRIVATE -Wall -Wextra)
endif()

if(MINGW)
    # Static-link the MinGW runtime so `sim.exe` is a single self-contained
    # file with no libstdc++-6.dll/libgcc_s_seh-1.dll/libwinpthread-1.dll
    # dependency to ship alongside it.
    target_link_options(sim PRIVATE -static)
endif()
