add_library(matrix_scripting STATIC
    scripting.cpp
)
add_library(Matrix::Scripting ALIAS matrix_scripting)

target_include_directories(matrix_scripting
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_scripting
    PUBLIC
        matrix_core
        matrix_scene
        matrix_build_options
)
