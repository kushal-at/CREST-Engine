add_library(matrix_particles STATIC
    particles.cpp
)
add_library(Matrix::Particles ALIAS matrix_particles)

target_include_directories(matrix_particles
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_particles
    PUBLIC
        matrix_core
        matrix_renderer2d
        matrix_build_options
)
