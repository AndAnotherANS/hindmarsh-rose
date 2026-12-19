cmake_minimum_required(VERSION 3.16)
project(hindmarsh_rose_multi_section LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(capd REQUIRED)
find_package(OpenMP)

add_executable(hr_chaos_proof
    hr_chaos_proof.cpp
    src/HSet.cpp
)

target_include_directories(hr_chaos_proof PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_options(hr_chaos_proof PRIVATE -O3 -frounding-math)
target_link_libraries(hr_chaos_proof PRIVATE capd::capd)
if(OpenMP_CXX_FOUND)
    target_link_libraries(hr_chaos_proof PRIVATE OpenMP::OpenMP_CXX)
endif()

