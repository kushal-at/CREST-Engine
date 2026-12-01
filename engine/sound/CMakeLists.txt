add_library(matrix_sound STATIC
    sound_synth.cpp
    sound_engine.cpp
)
add_library(Matrix::Sound ALIAS matrix_sound)

target_include_directories(matrix_sound
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_sound
    PUBLIC
        matrix_core
        matrix_audio
        matrix_renderer2d
        matrix_build_options
)
