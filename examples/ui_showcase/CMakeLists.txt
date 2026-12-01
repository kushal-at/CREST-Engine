add_executable(matrix_sample_ui_showcase main.cpp)
target_link_libraries(matrix_sample_ui_showcase PRIVATE Matrix::Engine Matrix::Renderer2D Matrix::UI matrix_build_options)
