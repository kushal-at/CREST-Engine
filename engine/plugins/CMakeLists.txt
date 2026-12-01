add_library(matrix_plugins STATIC
    plugin_manager.cpp
)
add_library(Matrix::Plugins ALIAS matrix_plugins)

target_include_directories(matrix_plugins
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_plugins
    PUBLIC
        matrix_core
        matrix_build_options
    PRIVATE
        $<$<NOT:$<PLATFORM_ID:Windows>>:${CMAKE_DL_LIBS}>
)
