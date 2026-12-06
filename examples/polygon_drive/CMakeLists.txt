set(POLYGON_DRIVE_SOURCES
    main.cpp
    beam_vehicle.cpp
    drive_audio.cpp
    open_world.cpp
    yellow_ui.cpp
)

if(ANDROID)
    add_library(crest_polygon_drive SHARED ${POLYGON_DRIVE_SOURCES})
    target_link_options(crest_polygon_drive PRIVATE "-u" "ANativeActivity_onCreate")
else()
    add_executable(crest_polygon_drive ${POLYGON_DRIVE_SOURCES})
endif()

target_link_libraries(crest_polygon_drive PRIVATE
    Matrix::Engine
    Matrix::Scene
    Matrix::Physics3D
    Matrix::UI
    Matrix::Sound
    matrix_build_options
)

if(NOT ANDROID)
    configure_file(assets/crest_logo_white.png "${CMAKE_BINARY_DIR}/bin/assets/crest_logo_white.png" COPYONLY)
    configure_file(assets/polygon_drive_title.png "${CMAKE_BINARY_DIR}/bin/assets/polygon_drive_title.png" COPYONLY)
    configure_file(assets/crest_logo_white.png "${CMAKE_BINARY_DIR}/bin/polygon_drive/assets/crest_logo_white.png" COPYONLY)
    configure_file(assets/polygon_drive_title.png "${CMAKE_BINARY_DIR}/bin/polygon_drive/assets/polygon_drive_title.png" COPYONLY)
endif()
