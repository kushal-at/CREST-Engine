add_library(matrix_jobs STATIC
    job_system.cpp
)
add_library(Matrix::Jobs ALIAS matrix_jobs)

target_include_directories(matrix_jobs
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_jobs
    PUBLIC
        matrix_core
        matrix_build_options
)
