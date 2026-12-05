add_executable(matrix_unit_core unit/test_core.cpp)
target_include_directories(matrix_unit_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_core PRIVATE Matrix::Engine matrix_build_options)
add_test(NAME unit_core COMMAND matrix_unit_core)

add_executable(matrix_unit_input unit/test_input.cpp)
target_include_directories(matrix_unit_input PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_input PRIVATE Matrix::Engine matrix_build_options)
add_test(NAME unit_input COMMAND matrix_unit_input)

add_executable(matrix_unit_capi unit/test_capi.cpp)
target_include_directories(matrix_unit_capi PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_capi PRIVATE Matrix::CAPI matrix_build_options)
add_test(NAME unit_capi COMMAND matrix_unit_capi)

add_executable(matrix_integration_runtime integration/test_runtime_loop.cpp)
target_include_directories(matrix_integration_runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_integration_runtime PRIVATE Matrix::Engine matrix_build_options)
add_test(NAME integration_runtime COMMAND matrix_integration_runtime)

add_executable(matrix_unit_renderer2d unit/test_renderer2d.cpp)
target_include_directories(matrix_unit_renderer2d PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_renderer2d PRIVATE Matrix::Engine Matrix::Renderer2D matrix_build_options)
add_test(NAME unit_renderer2d COMMAND matrix_unit_renderer2d)

add_executable(matrix_unit_ecs_scene unit/test_ecs_scene.cpp)
target_include_directories(matrix_unit_ecs_scene PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_ecs_scene PRIVATE Matrix::Engine Matrix::Scene matrix_build_options)
add_test(NAME unit_ecs_scene COMMAND matrix_unit_ecs_scene)

add_executable(matrix_unit_physics_audio unit/test_physics_audio.cpp)
target_include_directories(matrix_unit_physics_audio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_physics_audio PRIVATE Matrix::Engine Matrix::Physics2D Matrix::Audio matrix_build_options)
add_test(NAME unit_physics_audio COMMAND matrix_unit_physics_audio)

add_executable(matrix_unit_sound_engine unit/test_sound_engine.cpp)
target_include_directories(matrix_unit_sound_engine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_sound_engine PRIVATE Matrix::Engine Matrix::Sound Matrix::Scene matrix_build_options)
add_test(NAME unit_sound_engine COMMAND matrix_unit_sound_engine)

add_executable(matrix_unit_3d_systems unit/test_3d_systems.cpp)
target_include_directories(matrix_unit_3d_systems PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_3d_systems PRIVATE
    Matrix::Engine Matrix::Scene Matrix::Renderer3D Matrix::Physics3D Matrix::Audio matrix_build_options)
add_test(NAME unit_3d_systems COMMAND matrix_unit_3d_systems)

add_executable(matrix_unit_animation_tilemap unit/test_animation_tilemap.cpp)
target_include_directories(matrix_unit_animation_tilemap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_animation_tilemap PRIVATE Matrix::Engine Matrix::Animation Matrix::Tilemap matrix_build_options)
add_test(NAME unit_animation_tilemap COMMAND matrix_unit_animation_tilemap)

add_executable(matrix_unit_frostcrest unit/test_frostcrest.cpp)
target_include_directories(matrix_unit_frostcrest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_frostcrest PRIVATE Matrix::Engine Matrix::FrostCrest matrix_build_options)
add_test(NAME unit_frostcrest COMMAND matrix_unit_frostcrest)

add_executable(matrix_unit_phase7_8 unit/test_phase7_8_systems.cpp)
target_include_directories(matrix_unit_phase7_8 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_unit_phase7_8 PRIVATE
    Matrix::Engine Matrix::Particles Matrix::UI Matrix::Scripting
    Matrix::Navigation Matrix::Profiling Matrix::Plugins matrix_build_options)
if(MATRIX_ENABLE_NETWORKING)
    target_link_libraries(matrix_unit_phase7_8 PRIVATE Matrix::Networking)
    target_compile_definitions(matrix_unit_phase7_8 PRIVATE MATRIX_HAS_NETWORKING=1)
endif()
add_test(NAME unit_phase7_8 COMMAND matrix_unit_phase7_8)

add_executable(matrix_fuzz_parsers fuzz/fuzz_parsers.cpp)
target_include_directories(matrix_fuzz_parsers PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(matrix_fuzz_parsers PRIVATE Matrix::Engine Matrix::Scene Matrix::Tilemap matrix_build_options)
if(MATRIX_ENABLE_NETWORKING)
    target_link_libraries(matrix_fuzz_parsers PRIVATE Matrix::Networking)
    target_compile_definitions(matrix_fuzz_parsers PRIVATE MATRIX_HAS_NETWORKING=1)
endif()
add_test(NAME fuzz_parsers COMMAND matrix_fuzz_parsers)

if(TARGET crest_neon_arena)
    add_test(NAME neon_arena_smoke COMMAND crest_neon_arena --smoke)
endif()

if(TARGET crest_horizon_city)
    add_test(NAME horizon_city_smoke COMMAND crest_horizon_city --smoke)
endif()
