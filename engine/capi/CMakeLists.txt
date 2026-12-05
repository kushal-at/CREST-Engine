add_library(matrix_capi SHARED
    matrix_capi.cpp
)

add_library(Matrix::CAPI ALIAS matrix_capi)

target_compile_definitions(matrix_capi
    PRIVATE
        MATRIX_CAPI_BUILDING_DLL
)

target_include_directories(matrix_capi
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_capi
    PRIVATE
        matrix_runtime
        matrix_core
        matrix_memory
        matrix_input
        matrix_platform
        matrix_ecs
        matrix_scene
        matrix_physics2d
        matrix_physics3d
        matrix_audio
        matrix_sound
        matrix_renderer
        matrix_renderer2d
        matrix_renderer3d
        matrix_tilemap
        matrix_build_options
)
