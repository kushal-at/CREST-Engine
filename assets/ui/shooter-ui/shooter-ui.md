# RELAY shooter UI asset integration

Build the application, then run:

```powershell
python scripts/shooter_ui.py --output output/shooter-ui
```

The client uses `assetengine_ui_catalog` and `assetengine_ui_generate` through MCP,
then the normal AssetEngine SVG/PNG export services. All creation/rendering code
is native Rust. Geometry is explicit; typography uses cached outlines from the
bundled licensed font. Existing SVG policy remains unchanged: no external images,
font lookup, scripts or HTML are introduced into SVG assets.

## Deliverables

- `assets/`: semantic icons, six original weapon silhouettes, reusable controls,
  combat readouts, reticles, world markers, resource/quest/pickup notifications,
  nameplates, team cards, combat report, spectator/respawn states and progression.
- Every advertised component state is exported separately. Each reusable component
  also has a `-skin` SVG/PNG with outlined labels removed for runtime text.
- `screens/`: tactical and battle-royale transparent HUDs; synthetic-background
  HUD integration previews; armory, inventory, scoreboard, settings, pause, lobby,
  results, style board and icon board, all at 1920x1080.
- `catalog.json`: IDs, sizes, advertised states, nine-slice data and baseline text
  slots where provided. `tokens.json`: colors, spacing, rarity, safe area and anchors.
- `fonts/`: Rajdhani SemiBold and OFL license. SVGs contain outline paths and have
  no runtime font dependency. Use the font for dynamic and localized strings.
- `manifest.json`: project, immutable revision, source asset and artifact hashes.
- `contrast-report.json`: computed token-pair ratios. Research notes are included.

## Engine import

Use SVGs for scalable source and PNGs as ordinary RGBA UI textures. UI textures
normally need alpha blending, UI/unlit rendering, appropriate sRGB handling and
linear sampling. Test mipmap/filtering choices in your target engine. Import the
font through the engine's font pipeline and place dynamic text over `-skin` art.

Coordinates are pixels from top left. Text slot `baseline` is the baseline, not
the top edge of the text box. `align:center` uses the supplied x as its center.
Full-screen assets are reference compositions at 1080p; adapt anchors and safe
areas to target aspect ratios. Reticles use their texture center as pivot. Rotate
the damage-direction asset around its center to show the incoming direction.

Only `panel` has nine-slice insets. Stretch that background with 12px protected
edges; labels, icons and complete button screenshots must not be nine-sliced.
The SVG source permits custom sizes without altering the original pixel exports.

Sample names, timer values, scores, key bindings, minimap rooms, cooldowns and
weapon prices are presentation data. Replace them with actual game data. The
component catalog advertises exactly which generator states are supported.
These files do not implement executable menus, matchmaking, inventory logic,
real map extraction, character portraits or game-specific branding.

## Native API

`ui::generate_ui(UiSpec)` returns an editable SVG and `UiDefinition`.
`component` selects a catalog ID; `state` selects a supported variant. `preview`
adds the synthetic test fixture to HUD layouts. `no_text` removes native outline
glyphs while retaining icons/geometry. Unknown IDs and unsupported states produce
typed input errors. The same operations are available through MCP and CLI `call`.
