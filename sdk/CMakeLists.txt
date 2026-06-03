add_library(hh_sdk STATIC
    impl/kamui2.c
    impl/pvr_texture.c
    impl/ahf_archive.c
    impl/shinobi.c
    impl/audio64.c
    impl/sofdec.c
    impl/sg_mwa.c
    impl/sh4_runtime.c
)

target_include_directories(hh_sdk
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(hh_sdk
    ${SDL2_LINK_LIBRARIES}
    ${GL_LINK_LIBRARIES}
)
