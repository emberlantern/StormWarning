cmake_minimum_required(VERSION 3.22)
set(TARGET StormWarning)
project(${TARGET})

add_library(${TARGET} SHARED
    cpp/dllmain.cpp
)

target_include_directories(${TARGET} PRIVATE .)
target_link_libraries(${TARGET} PUBLIC UE4SS)