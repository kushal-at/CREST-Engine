# AssetEngine Integration in CREST

CREST integrates the **AssetEngine** vector authoring, revision store, and procedural asset pipeline natively across Rust tooling and the C++ runtime (`Matrix`).

## 1. Integrated Crates & Layout

- **`rust/assetengine_core`**: Content-addressed SQLite revision store (`.assetengine/assetengine.sqlite3`), restricted static SVG policy & `resvg`/`tiny-skia` PNG rasterizer, procedural generators (`sprites`, `scene`, `combat`, `ui`), durable job queue, and `UNSLOP` policy schema/gates.
- **`rust/assetengine_cli`**: Standalone `assetengine` binary providing the **MCP 2025-11-25** stdio server (`mcp`), background job supervisor (`work`), and strict UNSLOP-gated CLI (`call`, `tools`, `design-protocol`).
- **`rust/matrix_assetengine`**: Safe CREST converter bridge (`#![forbid(unsafe_code)]`) exposing dual-mode generation directly into CREST asset directories, `.matrixscene`, `.matrixtiles`, and `.matrixpack`.

## 2. Dual-Mode Design Policy

- **Agent / MCP mode (`assetengine mcp` / `assetengine call`)**: Preserves full strict **UNSLOP** enforcement (`design_commit` brief before authoring; 14-gate `design_review` PNG inspection before `asset_export`, `scene_export`, or `combat_export`).
- **Studio / CLI mode (`matrix_editor` Asset Studio tab & `matrix asset ...`)**: Allows one-click draft generation, SVG rasterization, and conversion directly into `assets/` and `scenes/` while still recording immutable SVG/document revisions under `<workspace>/.assetengine`.

## 3. CLI Usage (`matrix`)

```powershell
# Rasterize a static SVG to PNG
cargo run -p matrix_cli -- asset svg path/to/icon.svg assets/imported/icon.png

# Generate a fantasy 8x4 sprite sheet PNG + JSON metadata
cargo run -p matrix_cli -- asset sprite knight --size 128

# Generate a 2D scene (.matrixscene), autotile map (.matrixtiles), tileset PNG, prop atlas, and colliders
cargo run -p matrix_cli -- asset scene "Caldera" --projection side_view --biome volcanic --seed 42 --daytime dusk

# Generate combat effect/weapon/motion atlases or RELAY UI components
cargo run -p matrix_cli -- asset combat effects
cargo run -p matrix_cli -- asset ui health --no-text

# Pack assets/scenes/shaders into .matrixpack and auto-rasterize standalone valid SVGs
cargo run -p matrix_cli -- pack . build/game.matrixpack --rasterize-svgs
```

## 4. C++ Runtime & Editor Hooks

- **Sprite Sheet UV Rects**: `Matrix::ECS::SpriteComponent::uv` (`uv=` in `.matrixscene`, binary `MXSB` v5, and `matrix_scene_set_sprite_uv`) allows single entities to crop frames from `8x4` character sheets, `3x3` prop atlases, and combat atlases.
- **TileMap Tileset & Non-Square Atlas Rendering**: `Matrix::Tilemap::TileMap` supports `tileset=`, `tileset_grid=cols,rows`, and `def` lines in `.matrixtiles`, handles non-square atlases (`16x10` autotile sheets), and renders in both `matrix_editor` and `matrix_player` (via `--tiles` or companion `<scene>.matrixtiles`).
- **Live Editor Viewport (`matrix_capi`)**: Offscreen editor viewports on Windows initialize `BackendKind::Direct3D12` (falling back to `Null` only if D3D12 init fails), so generated PNG sprites and tilemaps render directly inside `matrix_editor`'s **Asset Studio** and **Scene Viewport**.
