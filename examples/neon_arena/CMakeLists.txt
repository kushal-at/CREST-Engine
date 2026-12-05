add_executable(crest_neon_arena main.cpp arena.cpp)
target_link_libraries(crest_neon_arena PRIVATE
    Matrix::Engine Matrix::Scene Matrix::Physics3D matrix_build_options)

configure_file(scenes/grid.matrixscene "${CMAKE_BINARY_DIR}/bin/neon_arena/grid.matrixscene" COPYONLY)

set(arena_assets n01.glb crawler.glb sentinel.glb juggernaut.glb warden.glb
    compressor.glb intake.glb gantry.glb pipe_rack.glb deck.obj foundry_deck.jpg)
foreach(asset IN LISTS arena_assets)
    configure_file("art/${asset}" "${CMAKE_BINARY_DIR}/bin/neon_arena/art/${asset}" COPYONLY)
endforeach()
