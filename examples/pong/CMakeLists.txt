add_executable(matrix_sample_pong main.cpp)
target_link_libraries(matrix_sample_pong PRIVATE Matrix::Engine Matrix::Renderer2D Matrix::Audio matrix_build_options)
