add_library(matrix_audio STATIC
    audio.cpp
)
add_library(Matrix::Audio ALIAS matrix_audio)

target_include_directories(matrix_audio
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_audio
    PUBLIC
        matrix_core
        matrix_renderer2d
        matrix_build_options
)

if(WIN32)
    target_link_libraries(matrix_audio
        PRIVATE
            ole32
    )
elseif(ANDROID)
    target_link_libraries(matrix_audio
        PRIVATE
            aaudio
    )
endif()
