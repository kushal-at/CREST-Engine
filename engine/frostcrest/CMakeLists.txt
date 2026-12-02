add_library(matrix_frostcrest STATIC
    frost_math.cpp
    frost_effect.cpp
    frost_renderer.cpp
    frost_manager.cpp
)
add_library(Matrix::FrostCrest ALIAS matrix_frostcrest)

target_include_directories(matrix_frostcrest
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_frostcrest
    PUBLIC
        matrix_core
        matrix_jobs
        matrix_renderer
        matrix_renderer2d
        matrix_renderer3d
        matrix_build_options
)
