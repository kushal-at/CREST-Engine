add_library(matrix_ecs STATIC
    ecs.cpp
)
add_library(Matrix::ECS ALIAS matrix_ecs)

target_include_directories(matrix_ecs
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_ecs
    PUBLIC
        matrix_core
        matrix_jobs
        matrix_memory
        matrix_renderer2d
        matrix_build_options
)
