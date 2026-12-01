add_executable(matrix_sample_physics_sandbox main.cpp)
target_link_libraries(matrix_sample_physics_sandbox PRIVATE Matrix::Engine Matrix::Renderer2D Matrix::Physics2D Matrix::Particles matrix_build_options)
