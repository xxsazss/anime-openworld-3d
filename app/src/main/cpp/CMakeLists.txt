cmake_minimum_required(VERSION 3.18.1)
project(anime_world)

add_library(anime_world SHARED
    native_renderer.cpp
    ../../../../core/world_core.c
)

target_include_directories(anime_world PRIVATE ../../../../core)
target_compile_options(anime_world PRIVATE -O2 -Wall)

find_library(log-lib log)
target_link_libraries(anime_world
    GLESv3
    EGL
    android
    m
    ${log-lib}
)
