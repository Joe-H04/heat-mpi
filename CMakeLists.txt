cmake_minimum_required(VERSION 3.16)
project(heat LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(MPI REQUIRED COMPONENTS CXX)

add_executable(heat
    src/main.cpp
    src/field.cpp
    src/serial.cpp
    src/strips.cpp
    src/blocks.cpp
)

# -O2 as required; -ffp-contract=off so x86-64 and ARM64 give identical results
target_compile_options(heat PRIVATE -O2 -ffp-contract=off -Wall -Wextra)
target_link_libraries(heat PRIVATE MPI::MPI_CXX)
