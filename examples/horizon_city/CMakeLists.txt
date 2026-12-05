set(HORIZON_CITY_SOURCES
    main.cpp
    vehicle_physics.cpp
    car_audio_dsp.cpp
    city_world.cpp
    post_process.cpp
)

if(ANDROID)
    add_library(crest_horizon_city SHARED ${HORIZON_CITY_SOURCES})
    target_link_options(crest_horizon_city PRIVATE "-u" "ANativeActivity_onCreate")
else()
    add_executable(crest_horizon_city ${HORIZON_CITY_SOURCES})
endif()

target_link_libraries(crest_horizon_city PRIVATE
    Matrix::Engine
    Matrix::Scene
    Matrix::Physics3D
    Matrix::UI
    Matrix::Sound
    matrix_build_options
)

if(NOT ANDROID)
    configure_file(horizon_hud.matrixpack "${CMAKE_BINARY_DIR}/bin/horizon_hud.matrixpack" COPYONLY)
    configure_file(horizon_hud.matrixpack "${CMAKE_BINARY_DIR}/bin/horizon_city/horizon_hud.matrixpack" COPYONLY)
endif()
