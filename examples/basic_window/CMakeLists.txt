add_executable(matrix_basic_window
    main.cpp
)

target_link_libraries(matrix_basic_window
    PRIVATE
        Matrix::Engine
        Matrix::Renderer2D
        matrix_build_options
)
