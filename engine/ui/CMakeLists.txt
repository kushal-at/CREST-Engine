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

set(RELAY_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/../../assets/ui/shooter-ui")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/bin/assets/ui/shooter-ui")
configure_file("${RELAY_ASSETS}/runtime-atlas.png" "${CMAKE_BINARY_DIR}/bin/assets/ui/shooter-ui/runtime-atlas.png" COPYONLY)
file(COPY "${RELAY_ASSETS}/fonts" DESTINATION "${CMAKE_BINARY_DIR}/bin/assets/ui/shooter-ui")
