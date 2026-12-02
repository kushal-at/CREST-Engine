add_library(matrix_ui STATIC
    ui.cpp
    ui_assets.cpp
    ui_font.cpp
)
add_library(Matrix::UI ALIAS matrix_ui)

target_include_directories(matrix_ui
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_ui
    PUBLIC
        matrix_core
        matrix_input
        matrix_renderer2d
        matrix_build_options
)

if (WIN32)
    target_link_libraries(matrix_ui PRIVATE gdi32)
endif()
