add_executable(mortal2d main.cpp)
target_link_libraries(mortal2d PRIVATE Matrix::Engine Matrix::Renderer2D Matrix::Audio matrix_build_options)
if(WIN32)
    enable_language(RC)
    target_sources(mortal2d PRIVATE game.rc)
    target_include_directories(mortal2d PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(mortal2d PRIVATE user32)
    target_link_options(mortal2d PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
endif()
add_custom_command(TARGET mortal2d POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:mortal2d>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:mortal2d>/assets"
)
