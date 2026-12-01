add_library(matrix_memory STATIC
    memory.cpp
)
add_library(Matrix::Memory ALIAS matrix_memory)

target_include_directories(matrix_memory
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_memory
    PUBLIC
        matrix_core
        matrix_build_options
)
