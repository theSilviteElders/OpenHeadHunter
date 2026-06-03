cmake_minimum_required(VERSION 3.16)
project(headhunter_port C)

set(CMAKE_C_STANDARD 11)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(GL REQUIRED gl)

add_subdirectory(sdk)

add_executable(headhunter
    src/main.c
    src/game_init.c
    src/game_main.c
    src/game_state.c
    src/ahf_manager.c
    src/aob_loader.c
)

target_link_libraries(headhunter
    hh_sdk
    ${SDL2_LINK_LIBRARIES}
    ${GL_LINK_LIBRARIES}
    m
)

target_include_directories(headhunter
    PRIVATE
        sdk/include
    ${SDL2_INCLUDE_DIRECTORIES}
    ${GL_INCLUDE_DIRECTORIES}
)
