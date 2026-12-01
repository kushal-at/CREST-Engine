add_executable(matrix_sample_platformer main.cpp)
target_link_libraries(matrix_sample_platformer PRIVATE Matrix::Engine Matrix::Renderer2D Matrix::Tilemap Matrix::Animation Matrix::Physics2D matrix_build_options)
