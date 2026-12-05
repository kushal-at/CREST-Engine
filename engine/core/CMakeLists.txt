add_library(matrix_core STATIC
    assert.cpp
    asset_pack.cpp
    clock.cpp
    engine.cpp
    logger.cpp
)

add_library(Matrix::Core ALIAS matrix_core)

target_include_directories(matrix_core
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_core
    PUBLIC
        matrix_build_options
)

if(ANDROID)
    target_link_libraries(matrix_core PRIVATE log)
endif()
