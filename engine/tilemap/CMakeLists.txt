add_library(matrix_tilemap STATIC
    tilemap.cpp
)
add_library(Matrix::Tilemap ALIAS matrix_tilemap)

target_include_directories(matrix_tilemap
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_tilemap
    PUBLIC
        matrix_core
        matrix_renderer2d
        matrix_build_options
)
