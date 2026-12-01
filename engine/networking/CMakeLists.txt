add_library(matrix_networking STATIC
    networking.cpp
)
add_library(Matrix::Networking ALIAS matrix_networking)

target_include_directories(matrix_networking
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_networking
    PUBLIC
        matrix_core
        matrix_build_options
)

if(WIN32)
    target_link_libraries(matrix_networking
        PRIVATE
            ws2_32
    )
endif()
