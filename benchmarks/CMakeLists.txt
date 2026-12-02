add_executable(matrix_bench_renderer2d renderer2d_benchmark.cpp)

target_link_libraries(matrix_bench_renderer2d
    PRIVATE
        Matrix::Engine
        Matrix::Renderer2D
        matrix_build_options
)

add_executable(matrix_bench_ecs ecs_benchmark.cpp)

target_link_libraries(matrix_bench_ecs
    PRIVATE
        Matrix::Core
        Matrix::Jobs
        Matrix::ECS
        matrix_build_options
)

add_executable(matrix_bench_frostcrest frostcrest_benchmark.cpp)

target_link_libraries(matrix_bench_frostcrest
    PRIVATE
        Matrix::Engine
        Matrix::FrostCrest
        matrix_build_options
)
