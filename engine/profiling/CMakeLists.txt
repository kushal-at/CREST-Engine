add_library(matrix_profiling STATIC
    profiler.cpp
)
add_library(Matrix::Profiling ALIAS matrix_profiling)

target_include_directories(matrix_profiling
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_profiling
    PUBLIC
        matrix_core
        matrix_build_options
)
