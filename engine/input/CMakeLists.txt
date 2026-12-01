add_library(matrix_input STATIC
    input_system.cpp
    input_types.cpp
)

add_library(Matrix::Input ALIAS matrix_input)

target_include_directories(matrix_input
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_input
    PUBLIC
        matrix_core
        matrix_build_options
)
