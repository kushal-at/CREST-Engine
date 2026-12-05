set(RENDERER_SOURCES
    rhi_factory.cpp
    rhi_null.cpp
    rhi_types.cpp
    shader_cache.cpp
)

if(WIN32)
    list(APPEND RENDERER_SOURCES rhi_d3d12.cpp)
elseif(ANDROID)
    list(APPEND RENDERER_SOURCES rhi_gles3.cpp)
endif()

add_library(matrix_renderer STATIC ${RENDERER_SOURCES})
add_library(Matrix::Renderer ALIAS matrix_renderer)

target_include_directories(matrix_renderer
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_renderer
    PUBLIC
        matrix_core
        matrix_build_options
)

if(WIN32)
    target_link_libraries(matrix_renderer
        PRIVATE
            d3d12
            dxgi
            d3dcompiler
            dxguid
    )
elseif(ANDROID)
    target_link_libraries(matrix_renderer
        PRIVATE
            EGL
            GLESv3
            android
    )
endif()
