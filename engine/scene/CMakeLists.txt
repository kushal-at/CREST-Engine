add_library(matrix_scene STATIC
    scene.cpp
)
add_library(Matrix::Scene ALIAS matrix_scene)

target_include_directories(matrix_scene
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_scene
    PUBLIC
        matrix_core
        matrix_ecs
        matrix_renderer2d
        matrix_renderer3d
        matrix_sound
        matrix_build_options
)
