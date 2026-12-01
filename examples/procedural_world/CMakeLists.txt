add_executable(matrix_sample_procedural_world main.cpp)
target_link_libraries(matrix_sample_procedural_world
    PRIVATE
        Matrix::Engine
        Matrix::Renderer2D
        Matrix::ECS
        Matrix::Scene
        Matrix::Physics2D
        Matrix::Audio
        Matrix::Tilemap
        Matrix::Particles
        Matrix::Navigation
        Matrix::UI
        matrix_build_options
)
