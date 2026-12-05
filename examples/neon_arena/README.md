# Neon Arena

Pilot N-01 through five waves in The Grid. Collect energy crystals, choose upgrades, and defeat the Warden. Neon Arena uses CREST’s native runtime, scene serializer, PBR lighting and shadows, 3D rigid-body debris, 2D HUD, spatial sound, and procedural music.

## Build and play

Run from the CREST root in a Visual Studio x64 Native Tools shell.

```powershell
cmake --preset win-msvc-relwithdebinfo
cmake --build --preset win-msvc-relwithdebinfo --target crest_neon_arena
./build/win-msvc-relwithdebinfo/bin/crest_neon_arena.exe
```

The executable uses `neon_arena/grid.matrixscene` beside it. Keep that directory with the executable when copying the sample to another location.

| Input | Action |
| --- | --- |
| Enter | Start, resume, or restart |
| WASD / mouse | Move / aim |
| Left mouse | Fire |
| Q / right mouse | EMP burst |
| Space | Dash |
| R | Reload |
| 1 / 2 | Switch rifle and scattergun |
| 1 / 2 / 3 on a level-up card | Select an upgrade |
| Tab | Show or hide build statistics |
| Esc / Backspace | Pause or resume / return to title from a menu |
| B on the title screen | Open the benchmark |
| F1 / F3 / F4 / F5 / F6 | Profiler / collision outlines / point lights / particles / shadows |
| M | Toggle audio |

## Edit The Grid

Open `examples/neon_arena/scenes/grid.matrixscene` using **Load Scene** in CREST Studio and switch the viewport to **3D**. Edit the arena geometry, lights, or camera and save the scene. `Portal 1` through `Portal 4` locate enemy spawns. Meshes named `Pillar …` become destructible cover using their horizontal position and scale. Keep portal locations within the arena rails.

Launch the native game with the edited file, or reconfigure CMake to refresh the staged copy.

```powershell
./build/win-msvc-relwithdebinfo/bin/crest_neon_arena.exe --scene ./examples/neon_arena/scenes/grid.matrixscene
```

[arena.hpp](arena.hpp) and [arena.cpp](arena.cpp) contain the gameplay tables and fixed-step simulation. [main.cpp](main.cpp) connects the game to CREST’s input, renderer, audio, physics, and scene. Rebuild `crest_neon_arena` after editing C++ gameplay. Studio’s Play button runs its own scene preview. Start `crest_neon_arena` to play the campaign.

## Benchmark and checks

Use Up and Down in benchmark mode to vary the enemy count from 12 to 120. The overlay shows mean FPS, 1% low FPS, CPU render and GPU frame times, draw calls, triangles, and 3D physics step time. Direct launch with `--benchmark` disables VSync and prints the measured summary at shutdown. Allow time for the GPU timing and frame-rate sample window to warm up.

```powershell
./build/win-msvc-relwithdebinfo/bin/crest_neon_arena.exe --benchmark 120 --frames 1800
./build/win-msvc-relwithdebinfo/bin/crest_neon_arena.exe --offscreen-check --capture neon_arena.ppm
ctest --preset win-msvc-relwithdebinfo -R neon_arena_smoke --output-on-failure
```

`--smoke` drives the full campaign with a scripted pilot using boosted damage, shield, and pickup range. `--offscreen-check` exercises actual Direct3D 12 rendering and verifies that the frame can be read back. Playable builds target Windows desktop with keyboard and mouse. The smoke test uses CREST’s headless Null backend.
