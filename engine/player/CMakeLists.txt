if(ANDROID)
    add_library(matrix_player SHARED main.cpp)
    target_link_options(matrix_player PRIVATE "-u" "ANativeActivity_onCreate")
else()
    add_executable(matrix_player main.cpp)
endif()

target_link_libraries(matrix_player
    PRIVATE
        matrix_runtime
        matrix_core
        matrix_platform
        matrix_input
        matrix_renderer
        matrix_renderer2d
        matrix_renderer3d
        matrix_ecs
        matrix_scene
        matrix_physics2d
        matrix_physics3d
        matrix_audio
        matrix_sound
        matrix_tilemap
        matrix_build_options
)
