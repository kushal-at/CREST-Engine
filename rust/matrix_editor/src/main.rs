#![forbid(unsafe_code)]

use eframe::egui;
use matrix_assetengine::{
    CombatAtlasRequest, CrestAssetStudio, GeneratorSceneSpec, SceneActor, SceneBiome,
    SceneDaytime, SceneProjection, SpriteArchetype, UiDefinition, UiSpec, UiState,
    archetype_slug, list_ui_catalog, pack_workspace_with_svgs,
};
use matrix_assets::AssetDatabase;
use matrix_build::find_player_executable;
use matrix_ffi::{
    abi_version, clear_log_callback, is_abi_compatible, live_memory_bytes, set_log_callback,
    sound_export_preset_wav, sound_preset_names, sound_preview_preset, BodyType, BodyType3D,
    Camera2DInfo, Camera3DInfo, ColliderShape, ColliderShape3D, Engine, EngineConfig, EntityRef,
    EntitySnapshot, Light3DInfo, LightType3D, LogLevel, MeshPrimitive3D, MeshRenderer3DInfo,
    PlayMode, RigidBody2DInfo, RigidBody3DInfo, SoundPreview, Transform3DInfo,
};
use std::collections::VecDeque;
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::ExitCode;
use std::sync::{Arc, Mutex};

fn scan_workspace_assets(workspace_root: &Path) -> AssetDatabase {
    let mut db = AssetDatabase::new();
    for dir in ["assets", "scenes", "examples", "shaders", "docs"] {
        let _ = db.scan_directory(&workspace_root.join(dir));
    }
    db
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
enum GizmoTool {
    Move,
    Rotate,
    Scale,
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
enum ViewportMode {
    Mode2D,
    Mode3D,
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
enum BottomTab {
    AssetBrowser,
    AssetStudio,
    Console,
    Profiler,
    TilemapEditor,
    SoundStudio,
    ProjectSettings,
}

struct ConsoleEntry {
    level: LogLevel,
    category: String,
    message: String,
}

#[derive(Clone, PartialEq, Eq)]
struct ViewportCacheKey {
    mode_tag: u8,
    vp_w: u32,
    vp_h: u32,
    cam3d_bits: [u32; 6],
    cam2d_bits: [u32; 3],
    show_physics_debug: bool,
    entities_digest: u64,
}

fn digest_entities(entities: &[EntitySnapshot]) -> u64 {
    let mut h: u64 = 0xcbf29ce484222325;
    let mix = |h: &mut u64, v: u64| {
        *h ^= v;
        *h = h.wrapping_mul(0x100000001b3);
    };
    mix(&mut h, entities.len() as u64);
    for e in entities {
        mix(&mut h, e.index as u64);
        mix(&mut h, e.generation as u64);
        mix(&mut h, e.world_pos_x.to_bits() as u64);
        mix(&mut h, e.world_pos_y.to_bits() as u64);
        mix(&mut h, e.rotation_radians.to_bits() as u64);
        mix(&mut h, e.scale_x.to_bits() as u64);
        mix(&mut h, e.scale_y.to_bits() as u64);
        mix(&mut h, e.size_x.to_bits() as u64);
        mix(&mut h, e.size_y.to_bits() as u64);
        mix(&mut h, e.layer as u64);
        mix(&mut h, e.has_sprite as u64);
        mix(&mut h, e.visible as u64);
        for c in e.color {
            mix(&mut h, c.to_bits() as u64);
        }
        for u in e.sprite_uv {
            mix(&mut h, u.to_bits() as u64);
        }
        for b in e.texture_path.as_bytes() {
            mix(&mut h, u64::from(*b));
        }
        if let Some(tr3) = &e.transform3d {
            for f in tr3.position {
                mix(&mut h, f.to_bits() as u64);
            }
            for f in tr3.rotation_quat {
                mix(&mut h, f.to_bits() as u64);
            }
            for f in tr3.scale {
                mix(&mut h, f.to_bits() as u64);
            }
        }
        if let Some(m3) = &e.mesh3d {
            mix(&mut h, m3.primitive as u64);
            mix(&mut h, m3.visible as u64);
            mix(&mut h, m3.cast_shadows as u64);
            mix(&mut h, m3.metallic.to_bits() as u64);
            mix(&mut h, m3.roughness.to_bits() as u64);
            for f in m3.albedo {
                mix(&mut h, f.to_bits() as u64);
            }
        }
        if let Some(l3) = &e.light3d {
            mix(&mut h, l3.light_type as u64);
            mix(&mut h, l3.intensity.to_bits() as u64);
            mix(&mut h, l3.range.to_bits() as u64);
            mix(&mut h, l3.cast_shadows as u64);
            for f in l3.color {
                mix(&mut h, f.to_bits() as u64);
            }
        }
    }
    h
}

struct MatrixEditorApp {
    engine: Engine,
    entities: Vec<EntitySnapshot>,
    selected_entity: Option<EntityRef>,
    play_mode: PlayMode,
    gizmo: GizmoTool,
    grid_snap: bool,
    grid_size: f32,
    dark_theme: bool,
    show_physics_debug: bool,

    cam_offset: egui::Vec2,
    cam_zoom: f32,
    viewport_mode: ViewportMode,
    cam3d_pos: [f32; 3],
    cam3d_yaw: f32,
    cam3d_pitch: f32,
    cam3d_fov: f32,
    viewport_texture: Option<egui::TextureHandle>,
    gpu_viewport_active: bool,
    entities_digest: u64,
    last_vp_cache_key: Option<ViewportCacheKey>,

    bottom_tab: BottomTab,
    hierarchy_filter: String,
    scene_path: String,
    status_banner: String,

    console_logs: Arc<Mutex<VecDeque<ConsoleEntry>>>,
    frame_times_ms: VecDeque<f32>,
    last_frame_instant: std::time::Instant,

    asset_db: AssetDatabase,
    workspace_root: PathBuf,
    command_palette_open: bool,
    command_query: String,

    // Interactive tilemap brush grid (16x10) synced with C++ TileMap
    tile_grid: [[u8; 16]; 10],
    active_tile_brush: u8,

    // CREST Sound Creator Studio state
    sound_presets: Vec<String>,
    sound_preset_idx: u32,
    sound_seed: u32,
    sound_variation: f32,
    sound_pitch: f32,
    sound_volume: f32,
    sound_reverb: f32,
    sound_delay: f32,
    sound_export_path: String,
    sound_preview: Option<SoundPreview>,

    // AssetEngine integration state
    asset_studio: Option<CrestAssetStudio>,
    ae_sprite_arch: SpriteArchetype,
    ae_sprite_size: u32,
    ae_sprite_name: String,
    ae_scene_name: String,
    ae_scene_proj: SceneProjection,
    ae_scene_biome: SceneBiome,
    ae_scene_daytime: SceneDaytime,
    ae_scene_seed: u32,
    ae_scene_cols: u32,
    ae_scene_rows: u32,
    ae_scene_tile_size: u32,
    ae_scene_colliders: bool,
    ae_scene_spawn_hero: bool,
    ae_combat_kind_idx: usize,
    ae_combat_arch: SpriteArchetype,
    ae_ui_catalog: Vec<UiDefinition>,
    ae_ui_selected_idx: usize,
    ae_ui_no_text: bool,
    ae_svg_input_path: String,
    ae_svg_out_rel: String,
    ae_last_output: String,
    tilemap_tileset_path: String,
    tilemap_cols: u32,
    tilemap_rows: u32,
    tilemap_file_path: String,
}

impl MatrixEditorApp {
    fn new(
        mut engine: Engine,
        console_logs: Arc<Mutex<VecDeque<ConsoleEntry>>>,
    ) -> Self {
        let workspace_root = env::current_dir().unwrap_or_else(|_| PathBuf::from("."));
        let asset_db = scan_workspace_assets(&workspace_root);
        let asset_studio = CrestAssetStudio::open(&workspace_root).ok();

        if engine.get_entities().map(|e| e.is_empty()).unwrap_or(true) {
            let _ = engine.load_sample_scene();
        }
        let entities = engine.get_entities().unwrap_or_default();
        let has_3d = entities
            .iter()
            .any(|e| e.transform3d.is_some() || e.mesh3d.is_some() || e.light3d.is_some());
        let selected_entity = entities.first().map(|e| e.entity_ref());
        let entities_digest = digest_entities(&entities);

        let sound_presets = sound_preset_names();
        let sound_preview = sound_preview_preset(0, 1337, 0.0, 1.0, 0.2, 0.0, 64).ok();

        Self {
            engine,
            entities,
            selected_entity,
            play_mode: PlayMode::Edit,
            gizmo: GizmoTool::Move,
            grid_snap: true,
            grid_size: 16.0,
            dark_theme: true,
            show_physics_debug: true,
            cam_offset: egui::Vec2::ZERO,
            cam_zoom: 1.0,
            viewport_mode: if has_3d {
                ViewportMode::Mode3D
            } else {
                ViewportMode::Mode2D
            },
            cam3d_pos: [0.0, 4.5, 11.0],
            cam3d_yaw: 0.0,
            cam3d_pitch: -0.32,
            cam3d_fov: 60.0,
            viewport_texture: None,
            gpu_viewport_active: false,
            entities_digest,
            last_vp_cache_key: None,
            bottom_tab: BottomTab::Console,
            hierarchy_filter: String::new(),
            scene_path: "editor_scene.matrixscene".to_string(),
            status_banner: "Ready".to_string(),
            console_logs,
            frame_times_ms: VecDeque::from(vec![16.6f32; 120]),
            last_frame_instant: std::time::Instant::now(),
            asset_db,
            workspace_root,
            command_palette_open: false,
            command_query: String::new(),
            tile_grid: [[0u8; 16]; 10],
            active_tile_brush: 1,
            sound_presets,
            sound_preset_idx: 0,
            sound_seed: 1337,
            sound_variation: 0.08,
            sound_pitch: 1.0,
            sound_volume: 0.9,
            sound_reverb: 0.20,
            sound_delay: 0.0,
            sound_export_path: "sfx_output.wav".to_string(),
            sound_preview,
            asset_studio,
            ae_sprite_arch: SpriteArchetype::Knight,
            ae_sprite_size: 128,
            ae_sprite_name: String::new(),
            ae_scene_name: "Emerald Clearing".to_string(),
            ae_scene_proj: SceneProjection::TopDown,
            ae_scene_biome: SceneBiome::Forest,
            ae_scene_daytime: SceneDaytime::Day,
            ae_scene_seed: 42,
            ae_scene_cols: 24,
            ae_scene_rows: 16,
            ae_scene_tile_size: 32,
            ae_scene_colliders: true,
            ae_scene_spawn_hero: true,
            ae_combat_kind_idx: 0,
            ae_combat_arch: SpriteArchetype::Knight,
            ae_ui_catalog: list_ui_catalog(),
            ae_ui_selected_idx: 0,
            ae_ui_no_text: false,
            ae_svg_input_path: "rust/assetengine_core/examples/inventory-icon.svg".to_string(),
            ae_svg_out_rel: "assets/generated/imported_icon.png".to_string(),
            ae_last_output: String::new(),
            tilemap_tileset_path: String::new(),
            tilemap_cols: 16,
            tilemap_rows: 10,
            tilemap_file_path: "scenes/emerald_clearing.matrixtiles".to_string(),
        }
    }

    fn refresh_entities(&mut self) {
        if let Ok(list) = self.engine.get_entities() {
            self.entities = list;
            self.entities_digest = digest_entities(&self.entities);
            if let Some(sel) = self.selected_entity {
                if !self.entities.iter().any(|e| e.entity_ref() == sel) {
                    self.selected_entity = self.entities.first().map(|e| e.entity_ref());
                }
            }
        }
    }

    fn snap_val(&self, v: f32) -> f32 {
        if self.grid_snap && self.grid_size > 0.5 {
            (v / self.grid_size).round() * self.grid_size
        } else {
            v
        }
    }

    fn archetype_combo(ui: &mut egui::Ui, salt: &str, value: &mut SpriteArchetype) {
        egui::ComboBox::from_id_salt(salt)
            .selected_text(archetype_slug(*value))
            .show_ui(ui, |ui| {
                ui.selectable_value(value, SpriteArchetype::Knight, "knight");
                ui.selectable_value(value, SpriteArchetype::ElfRanger, "elf_ranger");
                ui.selectable_value(value, SpriteArchetype::FireMage, "fire_mage");
                ui.selectable_value(value, SpriteArchetype::DwarfGuardian, "dwarf_guardian");
                ui.selectable_value(value, SpriteArchetype::OrcRogue, "orc_rogue");
            });
    }

    fn spawn_textured_sprite(
        &mut self,
        name: &str,
        size: [f32; 2],
        tex_path: &str,
        uv: [f32; 4],
        layer: i16,
    ) {
        if let Ok(ent) = self.engine.create_entity(name, None) {
            let _ = self
                .engine
                .set_sprite(ent, size[0], size[1], [1.0, 1.0, 1.0, 1.0], layer, true);
            let _ = self.engine.set_sprite_texture(ent, tex_path);
            let _ = self.engine.set_sprite_uv(ent, uv);
            self.viewport_mode = ViewportMode::Mode2D;
            self.selected_entity = Some(ent);
            self.last_vp_cache_key = None;
            self.refresh_entities();
        }
    }

    fn render_asset_studio_tab(&mut self, ui: &mut egui::Ui) {
        let Some(mut studio) = self.asset_studio.take() else {
            ui.label("AssetEngine workspace failed to initialize.");
            return;
        };

        ui.horizontal(|ui| {
            ui.strong(format!(
                "AssetEngine Studio (Dual Mode | Store: {})",
                studio.project_id()
            ));
            ui.separator();
            ui.label(&self.ae_last_output);
        });
        ui.separator();

        egui::ScrollArea::vertical().show(ui, |ui| {
            ui.columns(2, |cols| {
                // Left column: Fantasy Sprites, Combat Atlases, SVG->PNG
                cols[0].group(|ui| {
                    ui.strong("Fantasy Character Sprite Sheet (8x4)");
                    ui.horizontal(|ui| {
                        Self::archetype_combo(ui, "ae_sprite_arch", &mut self.ae_sprite_arch);
                        egui::ComboBox::from_id_salt("ae_sprite_sz")
                            .selected_text(format!("{}px", self.ae_sprite_size))
                            .show_ui(ui, |ui| {
                                ui.selectable_value(&mut self.ae_sprite_size, 64, "64px");
                                ui.selectable_value(&mut self.ae_sprite_size, 128, "128px");
                                ui.selectable_value(&mut self.ae_sprite_size, 256, "256px");
                            });
                        ui.add(
                            egui::TextEdit::singleline(&mut self.ae_sprite_name)
                                .hint_text("optional slug")
                                .desired_width(110.0),
                        );
                    });
                    ui.horizontal(|ui| {
                        let name_opt = if self.ae_sprite_name.trim().is_empty() {
                            None
                        } else {
                            Some(self.ae_sprite_name.trim())
                        };
                        if ui.button("Generate PNG").clicked() {
                            match studio.generate_sprite_sheet(
                                name_opt,
                                self.ae_sprite_arch,
                                self.ae_sprite_size,
                                "assets/generated/sprites",
                            ) {
                                Ok(rep) => {
                                    self.asset_db = scan_workspace_assets(&self.workspace_root);
                                    self.ae_last_output = format!(
                                        "Sprite {} ({}x{}) -> {}",
                                        archetype_slug(rep.archetype),
                                        rep.sheet_width,
                                        rep.sheet_height,
                                        rep.png_rel_path
                                    );
                                    self.status_banner = self.ae_last_output.clone();
                                }
                                Err(e) => self.status_banner = format!("Sprite error: {e}"),
                            }
                        }
                        if ui.button("Generate & Spawn Sprite").clicked() {
                            match studio.generate_sprite_sheet(
                                name_opt,
                                self.ae_sprite_arch,
                                self.ae_sprite_size,
                                "assets/generated/sprites",
                            ) {
                                Ok(rep) => {
                                    self.asset_db = scan_workspace_assets(&self.workspace_root);
                                    let f = rep.frame_size as f32;
                                    self.spawn_textured_sprite(
                                        archetype_slug(rep.archetype),
                                        [f, f],
                                        &rep.png_rel_path,
                                        rep.first_frame_uv,
                                        5,
                                    );
                                    self.ae_last_output =
                                        format!("Spawned {}", rep.png_rel_path);
                                    self.status_banner = self.ae_last_output.clone();
                                }
                                Err(e) => self.status_banner = format!("Sprite spawn error: {e}"),
                            }
                        }
                    });
                });

                cols[0].group(|ui| {
                    ui.strong("Combat & Shooter UI Generators");
                    ui.horizontal(|ui| {
                        let labels = ["Effects", "Weapons", "Motions"];
                        egui::ComboBox::from_id_salt("ae_combat_kind")
                            .selected_text(labels[self.ae_combat_kind_idx])
                            .show_ui(ui, |ui| {
                                ui.selectable_value(&mut self.ae_combat_kind_idx, 0, "Effects");
                                ui.selectable_value(&mut self.ae_combat_kind_idx, 1, "Weapons");
                                ui.selectable_value(&mut self.ae_combat_kind_idx, 2, "Motions");
                            });
                        if self.ae_combat_kind_idx == 2 {
                            Self::archetype_combo(ui, "ae_combat_arch", &mut self.ae_combat_arch);
                        }
                        if ui.button("Generate Combat Atlas").clicked() {
                            let req = match self.ae_combat_kind_idx {
                                0 => CombatAtlasRequest::Effects,
                                1 => CombatAtlasRequest::Weapons,
                                _ => CombatAtlasRequest::Motions(self.ae_combat_arch),
                            };
                            match studio.generate_combat_atlas(
                                None,
                                req,
                                "assets/generated/combat",
                            ) {
                                Ok(rep) => {
                                    self.asset_db = scan_workspace_assets(&self.workspace_root);
                                    self.ae_last_output = format!(
                                        "Atlas ({}x{}, {} frames) -> {}",
                                        rep.dimensions[0],
                                        rep.dimensions[1],
                                        rep.frame_count,
                                        rep.png_rel_path
                                    );
                                    self.status_banner = self.ae_last_output.clone();
                                }
                                Err(e) => self.status_banner = format!("Combat atlas error: {e}"),
                            }
                        }
                    });
                    ui.horizontal(|ui| {
                        let cur_id = self
                            .ae_ui_catalog
                            .get(self.ae_ui_selected_idx)
                            .map(|d| d.id.as_str())
                            .unwrap_or("health");
                        egui::ComboBox::from_id_salt("ae_ui_comp")
                            .selected_text(cur_id)
                            .show_ui(ui, |ui| {
                                for (i, d) in self.ae_ui_catalog.iter().enumerate() {
                                    ui.selectable_value(
                                        &mut self.ae_ui_selected_idx,
                                        i,
                                        format!("{} ({}x{})", d.id, d.dimensions[0], d.dimensions[1]),
                                    );
                                }
                            });
                        ui.checkbox(&mut self.ae_ui_no_text, "Skin Only");
                        if ui.button("Generate UI").clicked() {
                            let spec = UiSpec {
                                component: cur_id.to_string(),
                                state: UiState::Normal,
                                preview: false,
                                no_text: self.ae_ui_no_text,
                            };
                            match studio.generate_ui_component(None, spec, "assets/generated/ui") {
                                Ok(rep) => {
                                    self.asset_db = scan_workspace_assets(&self.workspace_root);
                                    self.ae_last_output = format!(
                                        "UI {} -> {}",
                                        rep.definition.id, rep.png_rel_path
                                    );
                                    self.status_banner = self.ae_last_output.clone();
                                }
                                Err(e) => self.status_banner = format!("UI error: {e}"),
                            }
                        }
                    });
                });

                // Right column: 2D Scene + TileMap converter & SVG Importer
                cols[1].group(|ui| {
                    ui.strong("2D Scene & Autotile TileMap -> .matrixscene / .matrixtiles");
                    ui.horizontal(|ui| {
                        ui.label("Name");
                        ui.add(
                            egui::TextEdit::singleline(&mut self.ae_scene_name)
                                .desired_width(140.0),
                        );
                        egui::ComboBox::from_id_salt("ae_scene_proj")
                            .selected_text(match self.ae_scene_proj {
                                SceneProjection::TopDown => "top_down",
                                SceneProjection::SideView => "side_view",
                            })
                            .show_ui(ui, |ui| {
                                ui.selectable_value(
                                    &mut self.ae_scene_proj,
                                    SceneProjection::TopDown,
                                    "top_down",
                                );
                                ui.selectable_value(
                                    &mut self.ae_scene_proj,
                                    SceneProjection::SideView,
                                    "side_view",
                                );
                            });
                        egui::ComboBox::from_id_salt("ae_scene_biome")
                            .selected_text(format!("{:?}", self.ae_scene_biome))
                            .show_ui(ui, |ui| {
                                ui.selectable_value(&mut self.ae_scene_biome, SceneBiome::Forest, "Forest");
                                ui.selectable_value(&mut self.ae_scene_biome, SceneBiome::Desert, "Desert");
                                ui.selectable_value(&mut self.ae_scene_biome, SceneBiome::Snow, "Snow");
                                ui.selectable_value(&mut self.ae_scene_biome, SceneBiome::Volcanic, "Volcanic");
                            });
                    });
                    ui.horizontal(|ui| {
                        ui.add(egui::DragValue::new(&mut self.ae_scene_seed).prefix("Seed:"));
                        ui.add(egui::DragValue::new(&mut self.ae_scene_cols).range(16..=48).prefix("Cols:"));
                        ui.add(egui::DragValue::new(&mut self.ae_scene_rows).range(12..=32).prefix("Rows:"));
                        egui::ComboBox::from_id_salt("ae_scene_day")
                            .selected_text(format!("{:?}", self.ae_scene_daytime))
                            .show_ui(ui, |ui| {
                                ui.selectable_value(&mut self.ae_scene_daytime, SceneDaytime::Dawn, "Dawn");
                                ui.selectable_value(&mut self.ae_scene_daytime, SceneDaytime::Day, "Day");
                                ui.selectable_value(&mut self.ae_scene_daytime, SceneDaytime::Dusk, "Dusk");
                                ui.selectable_value(&mut self.ae_scene_daytime, SceneDaytime::Night, "Night");
                            });
                        ui.checkbox(&mut self.ae_scene_colliders, "Colliders");
                        ui.checkbox(&mut self.ae_scene_spawn_hero, "Hero");
                    });
                    if ui.button("Generate & Load Scene + TileMap").clicked() {
                        let actors = if self.ae_scene_spawn_hero {
                            vec![SceneActor {
                                archetype: self.ae_sprite_arch,
                                cell: [self.ae_scene_cols / 3, self.ae_scene_rows / 2],
                                facing: 1,
                            }]
                        } else {
                            Vec::new()
                        };
                        let spec = GeneratorSceneSpec {
                            projection: self.ae_scene_proj,
                            biome: self.ae_scene_biome,
                            seed: self.ae_scene_seed,
                            columns: self.ae_scene_cols,
                            rows: self.ae_scene_rows,
                            tile_size: self.ae_scene_tile_size,
                            density: 64,
                            daytime: self.ae_scene_daytime,
                            props: Vec::new(),
                            actors,
                            overrides: Vec::new(),
                        };
                        match studio.generate_scene_to_crest(
                            &self.ae_scene_name,
                            spec,
                            self.ae_scene_colliders,
                        ) {
                            Ok(rep) => {
                                self.asset_db = scan_workspace_assets(&self.workspace_root);
                                let _ = self.engine.load_scene(&rep.scene_rel_path);
                                let _ = self.engine.load_tilemap_file(&rep.tiles_rel_path);
                                self.scene_path = rep.scene_rel_path.clone();
                                self.tilemap_file_path = rep.tiles_rel_path.clone();
                                self.tilemap_tileset_path = rep.tileset_rel_path.clone();
                                self.tilemap_cols = 16;
                                self.tilemap_rows = 10;
                                self.viewport_mode = ViewportMode::Mode2D;
                                self.last_vp_cache_key = None;
                                self.refresh_entities();
                                self.selected_entity = self.entities.first().map(|e| e.entity_ref());
                                self.ae_last_output = format!(
                                    "Loaded {} + {} ({} tiles, {} entities)",
                                    rep.scene_rel_path,
                                    rep.tiles_rel_path,
                                    rep.tile_count,
                                    rep.entity_count
                                );
                                self.status_banner = self.ae_last_output.clone();
                            }
                            Err(e) => self.status_banner = format!("Scene gen error: {e}"),
                        }
                    }
                });

                cols[1].group(|ui| {
                    ui.strong("Static SVG -> PNG Pipeline");
                    ui.horizontal(|ui| {
                        ui.label("SVG");
                        ui.add(
                            egui::TextEdit::singleline(&mut self.ae_svg_input_path)
                                .desired_width(210.0),
                        );
                        ui.label("->");
                        ui.add(
                            egui::TextEdit::singleline(&mut self.ae_svg_out_rel)
                                .desired_width(180.0),
                        );
                    });
                    ui.horizontal(|ui| {
                        if ui.button("Validate & Rasterize SVG").clicked() {
                            let in_path = Path::new(&self.ae_svg_input_path);
                            let resolved = if in_path.is_absolute() {
                                in_path.to_path_buf()
                            } else {
                                self.workspace_root.join(in_path)
                            };
                            match studio.import_svg_file(&resolved, Some(&self.ae_svg_out_rel), true)
                            {
                                Ok(rep) => {
                                    self.asset_db = scan_workspace_assets(&self.workspace_root);
                                    self.ae_last_output = format!(
                                        "SVG -> {} ({}x{})",
                                        rep.png_rel_path, rep.width, rep.height
                                    );
                                    self.status_banner = self.ae_last_output.clone();
                                }
                                Err(e) => self.status_banner = format!("SVG import error: {e}"),
                            }
                        }
                        if ui.button("Import & Spawn Sprite").clicked() {
                            let in_path = Path::new(&self.ae_svg_input_path);
                            let resolved = if in_path.is_absolute() {
                                in_path.to_path_buf()
                            } else {
                                self.workspace_root.join(in_path)
                            };
                            match studio.import_svg_file(&resolved, Some(&self.ae_svg_out_rel), true)
                            {
                                Ok(rep) => {
                                    self.asset_db = scan_workspace_assets(&self.workspace_root);
                                    let w = rep.width.max(32) as f32;
                                    let h = rep.height.max(32) as f32;
                                    self.spawn_textured_sprite(
                                        "ImportedSvgSprite",
                                        [w, h],
                                        &rep.png_rel_path,
                                        [0.0, 0.0, 1.0, 1.0],
                                        2,
                                    );
                                    self.ae_last_output =
                                        format!("Imported & spawned {}", rep.png_rel_path);
                                    self.status_banner = self.ae_last_output.clone();
                                }
                                Err(e) => self.status_banner = format!("SVG spawn error: {e}"),
                            }
                        }
                    });
                });
            });
        });

        self.asset_studio = Some(studio);
    }
}

impl eframe::App for MatrixEditorApp {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = ui.ctx().clone();
        let now = std::time::Instant::now();
        let dt_ms = (now - self.last_frame_instant).as_secs_f32() * 1000.0;
        self.last_frame_instant = now;
        if self.frame_times_ms.len() >= 180 {
            self.frame_times_ms.pop_front();
        }
        self.frame_times_ms.push_back(dt_ms);

        // Step the C++ runtime each editor frame
        let _ = self.engine.step();
        self.refresh_entities();

        if self.dark_theme {
            ctx.set_visuals(egui::Visuals::dark());
        } else {
            ctx.set_visuals(egui::Visuals::light());
        }

        // Global shortcuts: Ctrl+Z undo, Ctrl+Y redo, Ctrl+P command palette, W/E/R gizmo
        let typing = ctx.egui_wants_keyboard_input();
        ctx.input(|i| {
            if i.modifiers.ctrl && i.key_pressed(egui::Key::Z) {
                if let Ok(true) = self.engine.undo() {
                    self.status_banner = "Undo applied".to_string();
                }
            }
            if i.modifiers.ctrl && i.key_pressed(egui::Key::Y) {
                if let Ok(true) = self.engine.redo() {
                    self.status_banner = "Redo applied".to_string();
                }
            }
            if i.modifiers.ctrl && i.key_pressed(egui::Key::P) {
                self.command_palette_open = !self.command_palette_open;
            }
            if !typing && !i.modifiers.ctrl && !(self.viewport_mode == ViewportMode::Mode3D && i.pointer.secondary_down()) {
                if i.key_pressed(egui::Key::W) {
                    self.gizmo = GizmoTool::Move;
                } else if i.key_pressed(egui::Key::E) {
                    self.gizmo = GizmoTool::Rotate;
                } else if i.key_pressed(egui::Key::R) {
                    self.gizmo = GizmoTool::Scale;
                }
            }
        });

        // Top toolbar
        egui::Panel::top("top_toolbar").show(ui, |ui| {
            ui.horizontal_wrapped(|ui| {
                ui.strong("CREST Editor [Matrix 2D/3D]");
                ui.separator();

                if ui
                    .selectable_label(self.viewport_mode == ViewportMode::Mode2D, "2D")
                    .clicked()
                {
                    self.viewport_mode = ViewportMode::Mode2D;
                }
                if ui
                    .selectable_label(self.viewport_mode == ViewportMode::Mode3D, "3D")
                    .clicked()
                {
                    self.viewport_mode = ViewportMode::Mode3D;
                }
                if ui.button("Sample 3D").clicked() && self.engine.load_sample_scene_3d().is_ok() {
                    self.viewport_mode = ViewportMode::Mode3D;
                    self.refresh_entities();
                    self.selected_entity = self.entities.first().map(|e| e.entity_ref());
                    self.status_banner = "Loaded Sample 3D PBR Scene".to_string();
                }
                ui.separator();

                if ui
                    .selectable_label(self.gizmo == GizmoTool::Move, "Move (W)")
                    .clicked()
                {
                    self.gizmo = GizmoTool::Move;
                }
                if ui
                    .selectable_label(self.gizmo == GizmoTool::Rotate, "Rotate (E)")
                    .clicked()
                {
                    self.gizmo = GizmoTool::Rotate;
                }
                if ui
                    .selectable_label(self.gizmo == GizmoTool::Scale, "Scale (R)")
                    .clicked()
                {
                    self.gizmo = GizmoTool::Scale;
                }

                ui.separator();
                ui.checkbox(&mut self.grid_snap, "Snap");
                ui.add(egui::DragValue::new(&mut self.grid_size).range(4.0..=128.0).suffix("px"));
                ui.checkbox(&mut self.show_physics_debug, "Physics Bounds");

                ui.separator();
                let is_playing = self.play_mode == PlayMode::Playing;
                let is_paused = self.play_mode == PlayMode::Paused;

                if ui
                    .button(if is_playing { "Stop" } else { "Play" })
                    .clicked()
                {
                    let next = if is_playing || is_paused {
                        PlayMode::Edit
                    } else {
                        PlayMode::Playing
                    };
                    if self.engine.set_play_mode(next).is_ok() {
                        self.play_mode = next;
                        self.status_banner = format!("Mode: {:?}", next);
                    }
                }
                if (is_playing || is_paused)
                    && ui
                        .button(if is_paused { "Resume" } else { "Pause" })
                        .clicked()
                {
                    let next = if is_paused {
                        PlayMode::Playing
                    } else {
                        PlayMode::Paused
                    };
                    if self.engine.set_play_mode(next).is_ok() {
                        self.play_mode = next;
                    }
                }
                if is_paused && ui.button("Step Frame").clicked() {
                    let _ = self.engine.step_simulation();
                }

                ui.separator();
                if ui.button("Undo").clicked() {
                    let _ = self.engine.undo();
                }
                if ui.button("Redo").clicked() {
                    let _ = self.engine.redo();
                }

                ui.separator();
                if ui.button("Save Scene").clicked() {
                    match self.engine.save_scene(&self.scene_path) {
                        Ok(()) => self.status_banner = format!("Saved {}", self.scene_path),
                        Err(e) => self.status_banner = format!("Save error: {e}"),
                    }
                }
                if ui.button("Load Scene").clicked() {
                    match self.engine.load_scene(&self.scene_path) {
                        Ok(()) => {
                            let mut tiles = PathBuf::from(&self.scene_path);
                            tiles.set_extension("matrixtiles");
                            let tiles_str = tiles.to_string_lossy().replace('\\', "/");
                            if self.workspace_root.join(&tiles).is_file() || tiles.is_file() {
                                let _ = self.engine.load_tilemap_file(&tiles_str);
                                self.tilemap_file_path = tiles_str;
                            }
                            self.refresh_entities();
                            self.selected_entity = self.entities.first().map(|e| e.entity_ref());
                            self.status_banner = format!("Loaded {}", self.scene_path);
                        }
                        Err(e) => self.status_banner = format!("Load error: {e}"),
                    }
                }
                if ui.button("Launch Player").clicked() {
                    if let Err(e) = self.engine.save_scene(&self.scene_path) {
                        self.status_banner = format!("Save error: {e}");
                    } else if let Some(player_exe) = find_player_executable() {
                        match std::process::Command::new(&player_exe)
                            .arg("--scene")
                            .arg(&self.scene_path)
                            .spawn()
                        {
                            Ok(_) => self.status_banner = format!("Launched {}", player_exe.display()),
                            Err(e) => self.status_banner = format!("Launch error: {e}"),
                        }
                    } else {
                        self.status_banner = "matrix_player executable not found in build dir".to_string();
                    }
                }

                ui.separator();
                if ui
                    .button(if self.dark_theme { "Light Theme" } else { "Dark Theme" })
                    .clicked()
                {
                    self.dark_theme = !self.dark_theme;
                }
                if ui.button("Commands (Ctrl+P)").clicked() {
                    self.command_palette_open = !self.command_palette_open;
                }
            });
        });

        // Bottom panel: Asset Browser, Console, Profiler, Tilemap, Settings
        egui::Panel::bottom("bottom_dock")
            .resizable(true)
            .default_size(190.0)
            .show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.selectable_value(&mut self.bottom_tab, BottomTab::Console, "Console");
                    ui.selectable_value(
                        &mut self.bottom_tab,
                        BottomTab::AssetBrowser,
                        "Asset Browser",
                    );
                    ui.selectable_value(
                        &mut self.bottom_tab,
                        BottomTab::AssetStudio,
                        "Asset Studio",
                    );
                    ui.selectable_value(&mut self.bottom_tab, BottomTab::Profiler, "Profiler");
                    ui.selectable_value(
                        &mut self.bottom_tab,
                        BottomTab::TilemapEditor,
                        "Tilemap Editor",
                    );
                    ui.selectable_value(
                        &mut self.bottom_tab,
                        BottomTab::SoundStudio,
                        "Sound Studio",
                    );
                    ui.selectable_value(
                        &mut self.bottom_tab,
                        BottomTab::ProjectSettings,
                        "Project & Engine",
                    );
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        ui.label(&self.status_banner);
                    });
                });
                ui.separator();

                match self.bottom_tab {
                    BottomTab::Console => {
                        egui::ScrollArea::vertical().stick_to_bottom(true).show(ui, |ui| {
                            if let Ok(logs) = self.console_logs.lock() {
                                for entry in logs.iter() {
                                    ui.monospace(format!(
                                        "[{:?}][{}] {}",
                                        entry.level, entry.category, entry.message
                                    ));
                                }
                            }
                        });
                    }
                    BottomTab::AssetBrowser => {
                        ui.horizontal(|ui| {
                            if ui.button("Rescan Workspace").clicked() {
                                self.asset_db = scan_workspace_assets(&self.workspace_root);
                                self.status_banner =
                                    format!("Indexed {} assets", self.asset_db.len());
                            }
                            if ui.button("Build .matrixpack").clicked() {
                                let packed = self.asset_db.pack_to_bytes();
                                let out = self.workspace_root.join("build/demo.matrixpack");
                                if let Some(p) = out.parent() {
                                    let _ = fs::create_dir_all(p);
                                }
                                match fs::write(&out, &packed) {
                                    Ok(()) => {
                                        self.status_banner = format!(
                                            "Packed {} bytes -> {}",
                                            packed.len(),
                                            out.display()
                                        )
                                    }
                                    Err(e) => self.status_banner = format!("Pack error: {e}"),
                                }
                            }
                            if ui.button("Pack + Rasterize SVGs").clicked() {
                                let out = self.workspace_root.join("build/demo.matrixpack");
                                match pack_workspace_with_svgs(&self.workspace_root, &out, true) {
                                    Ok(rep) => {
                                        self.asset_db = scan_workspace_assets(&self.workspace_root);
                                        self.status_banner = format!(
                                            "Packed {} entries ({} SVGs rasterized, {} B)",
                                            rep.total_entries, rep.rasterized_svgs, rep.pack_bytes
                                        );
                                    }
                                    Err(e) => self.status_banner = format!("Pack SVG error: {e}"),
                                }
                            }
                        });
                        let mut spawn_tex: Option<String> = None;
                        let mut rasterize_svg: Option<String> = None;
                        egui::ScrollArea::vertical().show(ui, |ui| {
                            for rec in self.asset_db.all_records() {
                                ui.horizontal(|ui| {
                                    let lower = rec.relative_path.to_ascii_lowercase();
                                    if lower.ends_with(".png")
                                        || lower.ends_with(".tga")
                                        || lower.ends_with(".bmp")
                                    {
                                        if ui.small_button("Spawn").clicked() {
                                            spawn_tex = Some(rec.relative_path.clone());
                                        }
                                    } else if lower.ends_with(".svg")
                                        && ui.small_button("To PNG").clicked()
                                    {
                                        rasterize_svg = Some(rec.relative_path.clone());
                                    }
                                    ui.monospace(format!(
                                        "{}  ({} B)  id={}",
                                        rec.relative_path,
                                        rec.byte_size,
                                        &rec.id.to_hex()[..12]
                                    ));
                                });
                            }
                        });
                        if let Some(tex) = spawn_tex {
                            let label = Path::new(&tex)
                                .file_stem()
                                .and_then(|s| s.to_str())
                                .unwrap_or("Sprite");
                            if let Ok(ent) = self.engine.create_entity(label, None) {
                                let _ = self.engine.set_sprite(
                                    ent,
                                    64.0,
                                    64.0,
                                    [1.0, 1.0, 1.0, 1.0],
                                    2,
                                    true,
                                );
                                let _ = self.engine.set_sprite_texture(ent, &tex);
                                self.viewport_mode = ViewportMode::Mode2D;
                                self.selected_entity = Some(ent);
                                self.refresh_entities();
                                self.status_banner = format!("Spawned sprite from {tex}");
                            }
                        }
                        if let Some(svg_rel) = rasterize_svg {
                            if let Some(studio) = &mut self.asset_studio {
                                let src_abs = self.workspace_root.join(&svg_rel);
                                let mut out_rel = PathBuf::from(&svg_rel);
                                out_rel.set_extension("png");
                                let out_rel_str = out_rel.to_string_lossy().replace('\\', "/");
                                match studio.import_svg_file(&src_abs, Some(&out_rel_str), false) {
                                    Ok(rep) => {
                                        self.asset_db = scan_workspace_assets(&self.workspace_root);
                                        self.status_banner = format!(
                                            "Rasterized SVG ({}x{}) -> {}",
                                            rep.width, rep.height, rep.png_rel_path
                                        );
                                    }
                                    Err(e) => {
                                        self.status_banner = format!("SVG rasterize error: {e}")
                                    }
                                }
                            }
                        }
                    }
                    BottomTab::AssetStudio => {
                        self.render_asset_studio_tab(ui);
                    }
                    BottomTab::Profiler => {
                        let stats = self.engine.stats().unwrap_or_default();
                        let live_mem = live_memory_bytes();
                        let avg_dt: f32 = self.frame_times_ms.iter().sum::<f32>()
                            / (self.frame_times_ms.len().max(1) as f32);
                        ui.horizontal(|ui| {
                            ui.label(format!("UI Frame: {:.2} ms ({:.0} FPS)", avg_dt, 1000.0 / avg_dt.max(0.01)));
                            ui.separator();
                            ui.label(format!("C++ Runtime Frames: {}", stats.total_frames));
                            ui.separator();
                            ui.label(format!("Entities: {}", self.entities.len()));
                            ui.separator();
                            ui.label(format!("Tracked C++ Memory: {} KB", live_mem / 1024));
                        });
                        // Frame-time bar chart
                        let desired = egui::vec2(ui.available_width(), 95.0);
                        let (rect, _) = ui.allocate_exact_size(desired, egui::Sense::hover());
                        let painter = ui.painter_at(rect);
                        painter.rect_filled(rect, 4.0, egui::Color32::from_rgb(18, 22, 30));
                        let bar_w = rect.width() / (self.frame_times_ms.len().max(1) as f32);
                        for (i, &ms) in self.frame_times_ms.iter().enumerate() {
                            let h = (ms / 33.3).clamp(0.05, 1.0) * rect.height();
                            let x0 = rect.left() + (i as f32) * bar_w;
                            let col = if ms > 16.7 {
                                egui::Color32::from_rgb(235, 95, 75)
                            } else {
                                egui::Color32::from_rgb(70, 200, 140)
                            };
                            painter.rect_filled(
                                egui::Rect::from_min_max(
                                    egui::pos2(x0, rect.bottom() - h),
                                    egui::pos2(x0 + (bar_w - 1.0).max(1.0), rect.bottom()),
                                ),
                                0.0,
                                col,
                            );
                        }
                    }
                    BottomTab::TilemapEditor => {
                        ui.horizontal(|ui| {
                            ui.label("Brush:");
                            ui.selectable_value(&mut self.active_tile_brush, 0, "Erase");
                            ui.selectable_value(&mut self.active_tile_brush, 1, "Stone");
                            ui.selectable_value(&mut self.active_tile_brush, 2, "Grass");
                            ui.selectable_value(&mut self.active_tile_brush, 3, "Water");
                            ui.separator();
                            if ui.button("Clear Tilemap").clicked() {
                                self.tile_grid = [[0u8; 16]; 10];
                                let _ = self.engine.clear_tilemap();
                            }
                            ui.separator();
                            ui.label("Tileset:");
                            ui.add(
                                egui::TextEdit::singleline(&mut self.tilemap_tileset_path)
                                    .desired_width(180.0),
                            );
                            ui.add(egui::DragValue::new(&mut self.tilemap_cols).range(1..=64).prefix("C:"));
                            ui.add(egui::DragValue::new(&mut self.tilemap_rows).range(1..=64).prefix("R:"));
                            if ui.button("Apply").clicked() {
                                match self.engine.set_tilemap_tileset(
                                    &self.tilemap_tileset_path,
                                    self.tilemap_cols,
                                    self.tilemap_rows,
                                ) {
                                    Ok(()) => {
                                        self.last_vp_cache_key = None;
                                        self.status_banner = format!(
                                            "Applied tileset {} ({}x{})",
                                            self.tilemap_tileset_path,
                                            self.tilemap_cols,
                                            self.tilemap_rows
                                        );
                                    }
                                    Err(e) => self.status_banner = format!("Tileset error: {e}"),
                                }
                            }
                            ui.add(
                                egui::TextEdit::singleline(&mut self.tilemap_file_path)
                                    .desired_width(180.0),
                            );
                            if ui.button("Save .matrixtiles").clicked() {
                                match self.engine.save_tilemap_file(&self.tilemap_file_path) {
                                    Ok(()) => {
                                        self.status_banner =
                                            format!("Saved {}", self.tilemap_file_path)
                                    }
                                    Err(e) => self.status_banner = format!("Save tiles error: {e}"),
                                }
                            }
                            if ui.button("Load .matrixtiles").clicked() {
                                match self.engine.load_tilemap_file(&self.tilemap_file_path) {
                                    Ok(()) => {
                                        self.last_vp_cache_key = None;
                                        self.status_banner =
                                            format!("Loaded {}", self.tilemap_file_path);
                                    }
                                    Err(e) => self.status_banner = format!("Load tiles error: {e}"),
                                }
                            }
                        });
                        for r in 0..10 {
                            ui.horizontal(|ui| {
                                for c in 0..16 {
                                    let val = self.tile_grid[r][c];
                                    let col = match val {
                                        1 => egui::Color32::from_rgb(110, 115, 130),
                                        2 => egui::Color32::from_rgb(65, 175, 95),
                                        3 => egui::Color32::from_rgb(55, 145, 225),
                                        _ => egui::Color32::from_rgb(30, 34, 42),
                                    };
                                    let (rect, resp) = ui.allocate_exact_size(
                                        egui::vec2(18.0, 14.0),
                                        egui::Sense::click(),
                                    );
                                    ui.painter().rect_filled(rect, 2.0, col);
                                    if resp.clicked() || (resp.hovered() && ui.input(|i| i.pointer.primary_down())) {
                                        self.tile_grid[r][c] = self.active_tile_brush;
                                        let _ = self.engine.set_tile(
                                            c as i32 - 8,
                                            r as i32 - 5,
                                            u16::from(self.active_tile_brush),
                                        );
                                    }
                                }
                            });
                        }
                    }
                    BottomTab::SoundStudio => {
                        let mut dirty = false;
                        ui.horizontal(|ui| {
                            let cur_name = self
                                .sound_presets
                                .get(self.sound_preset_idx as usize)
                                .map(String::as_str)
                                .unwrap_or("UiClick");
                            egui::ComboBox::from_label("Preset")
                                .selected_text(cur_name)
                                .show_ui(ui, |ui| {
                                    for (idx, pname) in self.sound_presets.iter().enumerate() {
                                        if ui
                                            .selectable_value(
                                                &mut self.sound_preset_idx,
                                                idx as u32,
                                                pname,
                                            )
                                            .clicked()
                                        {
                                            dirty = true;
                                        }
                                    }
                                });
                            if ui.button("Play Sound").clicked() {
                                match self.engine.play_sound_preset(
                                    self.sound_preset_idx,
                                    self.sound_seed,
                                    self.sound_variation,
                                    self.sound_pitch,
                                    self.sound_volume,
                                    self.sound_reverb,
                                ) {
                                    Ok(()) => {
                                        self.status_banner = format!("Playing SFX: {cur_name}");
                                    }
                                    Err(e) => {
                                        self.status_banner = format!("Play error: {e}");
                                    }
                                }
                            }
                            if ui.button("Randomize Seed").clicked() {
                                self.sound_seed = self
                                    .sound_seed
                                    .wrapping_mul(1664525)
                                    .wrapping_add(1013904223);
                                dirty = true;
                            }
                            if ui.button("Export WAV").clicked() {
                                match sound_export_preset_wav(
                                    self.sound_preset_idx,
                                    self.sound_seed,
                                    self.sound_variation,
                                    self.sound_pitch,
                                    self.sound_reverb,
                                    self.sound_delay,
                                    &self.sound_export_path,
                                ) {
                                    Ok(()) => {
                                        self.status_banner =
                                            format!("Exported {}", self.sound_export_path);
                                    }
                                    Err(e) => {
                                        self.status_banner = format!("Export failed: {e}");
                                    }
                                }
                            }
                            if let Some(sel) = self.selected_entity {
                                if ui.button("Attach to Selected").clicked() {
                                    let uri = format!("sfx:{cur_name}");
                                    if self
                                        .engine
                                        .set_audio_source3d(
                                            sel,
                                            &uri,
                                            self.sound_volume,
                                            self.sound_pitch,
                                            35.0,
                                            self.sound_seed,
                                            self.sound_variation,
                                            false,
                                            true,
                                            true,
                                        )
                                        .is_ok()
                                    {
                                        self.status_banner =
                                            format!("Attached AudioSource3D ({uri})");
                                    }
                                }
                            }
                        });
                        ui.horizontal(|ui| {
                            dirty |= ui
                                .add(
                                    egui::Slider::new(&mut self.sound_pitch, 0.35..=2.5)
                                        .text("Pitch"),
                                )
                                .changed();
                            dirty |= ui
                                .add(
                                    egui::Slider::new(&mut self.sound_variation, 0.0..=0.5)
                                        .text("Mutate"),
                                )
                                .changed();
                            dirty |= ui
                                .add(
                                    egui::Slider::new(&mut self.sound_reverb, 0.0..=0.85)
                                        .text("Reverb"),
                                )
                                .changed();
                            dirty |= ui
                                .add(
                                    egui::Slider::new(&mut self.sound_delay, 0.0..=0.6)
                                        .text("Delay"),
                                )
                                .changed();
                            ui.add(
                                egui::Slider::new(&mut self.sound_volume, 0.0..=1.5)
                                    .text("Vol"),
                            );
                            ui.label("WAV:");
                            ui.text_edit_singleline(&mut self.sound_export_path);
                        });
                        if dirty {
                            self.sound_preview = sound_preview_preset(
                                self.sound_preset_idx,
                                self.sound_seed,
                                self.sound_variation,
                                self.sound_pitch,
                                self.sound_reverb,
                                self.sound_delay,
                                64,
                            )
                            .ok();
                        }
                        if let Some(prev) = &self.sound_preview {
                            ui.horizontal(|ui| {
                                ui.label(format!(
                                    "Duration: {:.2}s | RMS: {:.3} | Seed: {}",
                                    prev.duration_seconds, prev.rms, self.sound_seed
                                ));
                            });
                            let (rect, _) = ui.allocate_exact_size(
                                egui::vec2(ui.available_width().max(120.0), 54.0),
                                egui::Sense::hover(),
                            );
                            let painter = ui.painter_at(rect);
                            painter.rect_filled(
                                rect,
                                3.0,
                                egui::Color32::from_rgb(16, 20, 28),
                            );
                            let mid_y = rect.center().y;
                            let n = prev.peaks.len().max(1) as f32;
                            let bar_w = rect.width() / n;
                            for (i, amp) in prev.peaks.iter().enumerate() {
                                let h = (amp * rect.height() * 0.45).max(1.0);
                                let x = rect.left() + (i as f32) * bar_w;
                                painter.rect_filled(
                                    egui::Rect::from_min_max(
                                        egui::pos2(x + 0.5, mid_y - h),
                                        egui::pos2(x + bar_w - 0.5, mid_y + h),
                                    ),
                                    1.0,
                                    egui::Color32::from_rgb(65, 210, 185),
                                );
                            }
                        }
                    }
                    BottomTab::ProjectSettings => {
                        let abi = abi_version();
                        ui.label(format!(
                            "matrix_capi ABI: v{}.{}.{} (compatible={})",
                            abi.major,
                            abi.minor,
                            abi.patch,
                            is_abi_compatible()
                        ));
                        ui.horizontal(|ui| {
                            ui.label("Scene File:");
                            ui.text_edit_singleline(&mut self.scene_path);
                        });
                        ui.label(format!("Workspace Root: {}", self.workspace_root.display()));
                    }
                }
            });

        // Left panel: Hierarchy
        egui::Panel::left("hierarchy_panel")
            .resizable(true)
            .default_size(220.0)
            .show(ui, |ui| {
                ui.heading("Hierarchy");
                ui.horizontal(|ui| {
                    if ui.button("+ Entity").clicked() {
                        if let Ok(ent) = self.engine.create_entity("NewEntity", None) {
                            let _ = self.engine.set_sprite(ent, 40.0, 40.0, [0.3, 0.85, 0.95, 1.0], 0, true);
                            self.selected_entity = Some(ent);
                            self.refresh_entities();
                        }
                    }
                    if let Some(sel) = self.selected_entity {
                        if ui.button("Delete").clicked() {
                            let _ = self.engine.destroy_entity(sel);
                            self.selected_entity = None;
                            self.refresh_entities();
                        }
                    }
                });
                ui.text_edit_singleline(&mut self.hierarchy_filter);
                ui.separator();

                egui::ScrollArea::vertical().show(ui, |ui| {
                    let filter_lower = self.hierarchy_filter.to_lowercase();
                    for e in &self.entities {
                        if !filter_lower.is_empty() && !e.name.to_lowercase().contains(&filter_lower) {
                            continue;
                        }
                        let is_sel = self.selected_entity == Some(e.entity_ref());
                        let label = format!("{} (#{})", e.name, e.index);
                        if ui.selectable_label(is_sel, label).clicked() {
                            self.selected_entity = Some(e.entity_ref());
                        }
                    }
                });
            });

        // Right panel: Inspector
        egui::Panel::right("inspector_panel")
            .resizable(true)
            .default_size(270.0)
            .show(ui, |ui| {
                ui.heading("Inspector");
                ui.separator();

                let Some(sel_ref) = self.selected_entity else {
                    ui.label("Select an entity in the Hierarchy or Viewport.");
                    return;
                };
                let Some(ent) = self.entities.iter().find(|e| e.entity_ref() == sel_ref).cloned() else {
                    ui.label("Entity no longer exists.");
                    return;
                };

                ui.strong(&ent.name);
                ui.label(format!("EntityId(index={}, gen={})", ent.index, ent.generation));
                ui.separator();

                let mut px = ent.pos_x;
                let mut py = ent.pos_y;
                let mut rot_deg = ent.rotation_radians.to_degrees();
                let mut sx = ent.scale_x;
                let mut sy = ent.scale_y;
                let mut changed_tr = false;

                ui.collapsing("Transform2D", |ui| {
                    ui.horizontal(|ui| {
                        ui.label("Pos X");
                        changed_tr |= ui.add(egui::DragValue::new(&mut px).speed(1.0)).changed();
                        ui.label("Y");
                        changed_tr |= ui.add(egui::DragValue::new(&mut py).speed(1.0)).changed();
                    });
                    ui.horizontal(|ui| {
                        ui.label("Rotation (deg)");
                        changed_tr |= ui.add(egui::DragValue::new(&mut rot_deg).speed(1.0)).changed();
                    });
                    ui.horizontal(|ui| {
                        ui.label("Scale X");
                        changed_tr |= ui.add(egui::DragValue::new(&mut sx).speed(0.05)).changed();
                        ui.label("Y");
                        changed_tr |= ui.add(egui::DragValue::new(&mut sy).speed(0.05)).changed();
                    });
                });

                if changed_tr {
                    let _ = self.engine.set_transform(
                        ent.entity_ref(),
                        px,
                        py,
                        rot_deg.to_radians(),
                        sx,
                        sy,
                    );
                }

                if ent.has_sprite {
                    let mut w = ent.size_x;
                    let mut h = ent.size_y;
                    let mut col = ent.color;
                    let mut layer = ent.layer;
                    let mut vis = ent.visible;
                    let mut tex_path = ent.texture_path.clone();
                    let mut uv = ent.sprite_uv;
                    let mut changed_sp = false;
                    let mut changed_tex = false;
                    let mut changed_uv = false;

                    ui.collapsing("SpriteComponent", |ui| {
                        ui.horizontal(|ui| {
                            ui.label("Size W");
                            changed_sp |= ui.add(egui::DragValue::new(&mut w).range(1.0..=2048.0)).changed();
                            ui.label("H");
                            changed_sp |= ui.add(egui::DragValue::new(&mut h).range(1.0..=2048.0)).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Color");
                            changed_sp |= ui.color_edit_button_rgba_unmultiplied(&mut col).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Layer");
                            changed_sp |= ui.add(egui::DragValue::new(&mut layer)).changed();
                            changed_sp |= ui.checkbox(&mut vis, "Visible").changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Texture");
                            changed_tex |= ui.text_edit_singleline(&mut tex_path).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("UV");
                            changed_uv |= ui.add(egui::DragValue::new(&mut uv[0]).speed(0.01).range(0.0..=1.0)).changed();
                            changed_uv |= ui.add(egui::DragValue::new(&mut uv[1]).speed(0.01).range(0.0..=1.0)).changed();
                            changed_uv |= ui.add(egui::DragValue::new(&mut uv[2]).speed(0.01).range(0.001..=1.0)).changed();
                            changed_uv |= ui.add(egui::DragValue::new(&mut uv[3]).speed(0.01).range(0.001..=1.0)).changed();
                            if ui.small_button("1:1").clicked() {
                                uv = [0.0, 0.0, 1.0, 1.0];
                                changed_uv = true;
                            }
                        });
                    });

                    if changed_sp {
                        let _ = self.engine.set_sprite(ent.entity_ref(), w, h, col, layer, vis);
                    }
                    if changed_tex {
                        let _ = self.engine.set_sprite_texture(ent.entity_ref(), &tex_path);
                    }
                    if changed_uv {
                        let _ = self.engine.set_sprite_uv(ent.entity_ref(), uv);
                    }
                } else if ui.button("+ Add SpriteComponent").clicked() {
                    let _ = self.engine.set_sprite(ent.entity_ref(), 48.0, 48.0, [1.0, 1.0, 1.0, 1.0], 0, true);
                }

                if let Some(mut rb) = ent.rigidbody {
                    let mut changed_rb = false;
                    let mut remove_rb = false;
                    ui.collapsing("RigidBody2DComponent", |ui| {
                        ui.horizontal(|ui| {
                            ui.label("Type");
                            egui::ComboBox::from_id_salt("rb_type")
                                .selected_text(format!("{:?}", rb.body_type))
                                .show_ui(ui, |ui| {
                                    changed_rb |= ui.selectable_value(&mut rb.body_type, BodyType::Static, "Static").changed();
                                    changed_rb |= ui.selectable_value(&mut rb.body_type, BodyType::Dynamic, "Dynamic").changed();
                                    changed_rb |= ui.selectable_value(&mut rb.body_type, BodyType::Kinematic, "Kinematic").changed();
                                });
                            egui::ComboBox::from_id_salt("rb_shape")
                                .selected_text(format!("{:?}", rb.shape))
                                .show_ui(ui, |ui| {
                                    changed_rb |= ui.selectable_value(&mut rb.shape, ColliderShape::Box, "Box").changed();
                                    changed_rb |= ui.selectable_value(&mut rb.shape, ColliderShape::Circle, "Circle").changed();
                                    changed_rb |= ui.selectable_value(&mut rb.shape, ColliderShape::Capsule, "Capsule").changed();
                                });
                        });
                        ui.horizontal(|ui| {
                            ui.label("Half X/Y");
                            changed_rb |= ui.add(egui::DragValue::new(&mut rb.half_x).range(1.0..=2048.0)).changed();
                            changed_rb |= ui.add(egui::DragValue::new(&mut rb.half_y).range(1.0..=2048.0)).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Radius");
                            changed_rb |= ui.add(egui::DragValue::new(&mut rb.radius).range(1.0..=1024.0)).changed();
                            ui.label("Gravity");
                            changed_rb |= ui.add(egui::DragValue::new(&mut rb.gravity_scale).speed(0.1)).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Friction");
                            changed_rb |= ui.add(egui::DragValue::new(&mut rb.friction).range(0.0..=2.0).speed(0.05)).changed();
                            ui.label("Restit");
                            changed_rb |= ui.add(egui::DragValue::new(&mut rb.restitution).range(0.0..=1.0).speed(0.05)).changed();
                        });
                        ui.horizontal(|ui| {
                            changed_rb |= ui.checkbox(&mut rb.fixed_rotation, "Fixed Rot").changed();
                            changed_rb |= ui.checkbox(&mut rb.is_trigger, "Trigger").changed();
                            if ui.button("Remove RB").clicked() {
                                remove_rb = true;
                            }
                        });
                    });
                    if remove_rb {
                        let _ = self.engine.remove_rigidbody(ent.entity_ref());
                    } else if changed_rb {
                        let _ = self.engine.set_rigidbody(ent.entity_ref(), &rb);
                    }
                } else if ui.button("+ Add RigidBody2D").clicked() {
                    let _ = self.engine.set_rigidbody(ent.entity_ref(), &RigidBody2DInfo::default());
                }

                if let Some(mut cam) = ent.camera {
                    let mut changed_cam = false;
                    ui.collapsing("CameraComponent", |ui| {
                        ui.horizontal(|ui| {
                            ui.label("Zoom");
                            changed_cam |= ui.add(egui::DragValue::new(&mut cam.zoom).range(0.1..=8.0).speed(0.05)).changed();
                        });
                        ui.horizontal(|ui| {
                            changed_cam |= ui.checkbox(&mut cam.primary, "Primary").changed();
                            changed_cam |= ui.checkbox(&mut cam.pixel_perfect, "Pixel Perfect").changed();
                        });
                    });
                    if changed_cam {
                        let _ = self.engine.set_camera(ent.entity_ref(), &cam);
                    }
                } else if ui.button("+ Add CameraComponent").clicked() {
                    let _ = self.engine.set_camera(
                        ent.entity_ref(),
                        &Camera2DInfo {
                            zoom: 1.0,
                            primary: true,
                            pixel_perfect: false,
                        },
                    );
                }

                if let Some(mut tags_val) = ent.tags {
                    let mut changed_tags = false;
                    ui.collapsing("TagComponent", |ui| {
                        changed_tags |= ui.add(egui::DragValue::new(&mut tags_val)).changed();
                    });
                    if changed_tags {
                        let _ = self.engine.set_tags(ent.entity_ref(), tags_val);
                    }
                } else if ui.button("+ Add TagComponent").clicked() {
                    let _ = self.engine.set_tags(ent.entity_ref(), 1);
                }

                ui.separator();
                ui.strong("3D Components");

                if let Some(mut tr3) = ent.transform3d {
                    let mut changed_tr3 = false;
                    ui.collapsing("Transform3D", |ui| {
                        ui.horizontal(|ui| {
                            ui.label("Pos");
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.position[0]).speed(0.1).prefix("X:")).changed();
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.position[1]).speed(0.1).prefix("Y:")).changed();
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.position[2]).speed(0.1).prefix("Z:")).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Quat");
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.rotation_quat[0]).speed(0.02)).changed();
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.rotation_quat[1]).speed(0.02)).changed();
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.rotation_quat[2]).speed(0.02)).changed();
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.rotation_quat[3]).speed(0.02)).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Scale");
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.scale[0]).speed(0.05).prefix("X:")).changed();
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.scale[1]).speed(0.05).prefix("Y:")).changed();
                            changed_tr3 |= ui.add(egui::DragValue::new(&mut tr3.scale[2]).speed(0.05).prefix("Z:")).changed();
                        });
                    });
                    if changed_tr3 {
                        let q_len = (tr3.rotation_quat[0] * tr3.rotation_quat[0]
                            + tr3.rotation_quat[1] * tr3.rotation_quat[1]
                            + tr3.rotation_quat[2] * tr3.rotation_quat[2]
                            + tr3.rotation_quat[3] * tr3.rotation_quat[3])
                            .sqrt();
                        if q_len > 1e-4 {
                            for q in &mut tr3.rotation_quat {
                                *q /= q_len;
                            }
                        } else {
                            tr3.rotation_quat = [0.0, 0.0, 0.0, 1.0];
                        }
                        let _ = self.engine.set_transform3d(ent.entity_ref(), &tr3);
                    }
                } else if ui.button("+ Add Transform3D").clicked() {
                    let _ = self.engine.set_transform3d(ent.entity_ref(), &Transform3DInfo::default());
                }

                if let Some(mut mesh3) = ent.mesh3d {
                    let mut changed_m3 = false;
                    ui.collapsing("MeshRenderer3DComponent", |ui| {
                        ui.horizontal(|ui| {
                            ui.label("Primitive");
                            egui::ComboBox::from_id_salt("mesh3d_prim")
                                .selected_text(format!("{:?}", mesh3.primitive))
                                .show_ui(ui, |ui| {
                                    changed_m3 |= ui.selectable_value(&mut mesh3.primitive, MeshPrimitive3D::Cube, "Cube").changed();
                                    changed_m3 |= ui.selectable_value(&mut mesh3.primitive, MeshPrimitive3D::Plane, "Plane").changed();
                                    changed_m3 |= ui.selectable_value(&mut mesh3.primitive, MeshPrimitive3D::Sphere, "Sphere").changed();
                                    changed_m3 |= ui.selectable_value(&mut mesh3.primitive, MeshPrimitive3D::Capsule, "Capsule").changed();
                                    changed_m3 |= ui.selectable_value(&mut mesh3.primitive, MeshPrimitive3D::Cylinder, "Cylinder").changed();
                                    changed_m3 |= ui.selectable_value(&mut mesh3.primitive, MeshPrimitive3D::ObjAsset, "ObjAsset").changed();
                                    changed_m3 |= ui.selectable_value(&mut mesh3.primitive, MeshPrimitive3D::SkinnedGlb, "SkinnedGlb").changed();
                                });
                        });
                        ui.horizontal(|ui| {
                            ui.label("Albedo");
                            changed_m3 |= ui.color_edit_button_rgba_unmultiplied(&mut mesh3.albedo).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Metal");
                            changed_m3 |= ui.add(egui::Slider::new(&mut mesh3.metallic, 0.0..=1.0)).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Rough");
                            changed_m3 |= ui.add(egui::Slider::new(&mut mesh3.roughness, 0.04..=1.0)).changed();
                        });
                        ui.horizontal(|ui| {
                            changed_m3 |= ui.checkbox(&mut mesh3.cast_shadows, "Shadows").changed();
                            changed_m3 |= ui.checkbox(&mut mesh3.visible, "Visible").changed();
                        });
                    });
                    if changed_m3 {
                        let _ = self.engine.set_mesh3d(ent.entity_ref(), &mesh3);
                    }
                } else if ui.button("+ Add MeshRenderer3D").clicked() {
                    let _ = self.engine.set_mesh3d(ent.entity_ref(), &MeshRenderer3DInfo::default());
                }

                if let Some(mut light3) = ent.light3d {
                    let mut changed_l3 = false;
                    ui.collapsing("Light3DComponent", |ui| {
                        ui.horizontal(|ui| {
                            ui.label("Type");
                            egui::ComboBox::from_id_salt("light3d_type")
                                .selected_text(format!("{:?}", light3.light_type))
                                .show_ui(ui, |ui| {
                                    changed_l3 |= ui.selectable_value(&mut light3.light_type, LightType3D::Directional, "Directional").changed();
                                    changed_l3 |= ui.selectable_value(&mut light3.light_type, LightType3D::Point, "Point").changed();
                                    changed_l3 |= ui.selectable_value(&mut light3.light_type, LightType3D::Spot, "Spot").changed();
                                });
                        });
                        ui.horizontal(|ui| {
                            ui.label("Color");
                            changed_l3 |= ui.color_edit_button_rgba_unmultiplied(&mut light3.color).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Intensity");
                            changed_l3 |= ui.add(egui::DragValue::new(&mut light3.intensity).range(0.0..=50.0).speed(0.1)).changed();
                            ui.label("Range");
                            changed_l3 |= ui.add(egui::DragValue::new(&mut light3.range).range(0.5..=200.0).speed(0.5)).changed();
                        });
                        changed_l3 |= ui.checkbox(&mut light3.cast_shadows, "Cast Shadows").changed();
                    });
                    if changed_l3 {
                        let _ = self.engine.set_light3d(ent.entity_ref(), &light3);
                    }
                } else if ui.button("+ Add Light3D").clicked() {
                    let _ = self.engine.set_light3d(ent.entity_ref(), &Light3DInfo::default());
                }

                if let Some(mut cam3) = ent.camera3d {
                    let mut changed_c3 = false;
                    ui.collapsing("Camera3DComponent", |ui| {
                        ui.horizontal(|ui| {
                            ui.label("FOV");
                            changed_c3 |= ui.add(egui::DragValue::new(&mut cam3.fov_deg).range(20.0..=120.0)).changed();
                            changed_c3 |= ui.checkbox(&mut cam3.primary, "Primary").changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Near");
                            changed_c3 |= ui.add(egui::DragValue::new(&mut cam3.near_plane).range(0.01..=10.0).speed(0.05)).changed();
                            ui.label("Far");
                            changed_c3 |= ui.add(egui::DragValue::new(&mut cam3.far_plane).range(10.0..=2000.0)).changed();
                        });
                    });
                    if changed_c3 {
                        let _ = self.engine.set_camera3d(ent.entity_ref(), &cam3);
                    }
                } else if ui.button("+ Add Camera3D").clicked() {
                    let _ = self.engine.set_camera3d(ent.entity_ref(), &Camera3DInfo::default());
                }

                if let Some(mut rb3) = ent.rigidbody3d {
                    let mut changed_rb3 = false;
                    let mut remove_rb3 = false;
                    ui.collapsing("RigidBody3DComponent", |ui| {
                        ui.horizontal(|ui| {
                            egui::ComboBox::from_id_salt("rb3d_type")
                                .selected_text(format!("{:?}", rb3.body_type))
                                .show_ui(ui, |ui| {
                                    changed_rb3 |= ui.selectable_value(&mut rb3.body_type, BodyType3D::Static, "Static").changed();
                                    changed_rb3 |= ui.selectable_value(&mut rb3.body_type, BodyType3D::Dynamic, "Dynamic").changed();
                                    changed_rb3 |= ui.selectable_value(&mut rb3.body_type, BodyType3D::Kinematic, "Kinematic").changed();
                                });
                            egui::ComboBox::from_id_salt("rb3d_shape")
                                .selected_text(format!("{:?}", rb3.shape))
                                .show_ui(ui, |ui| {
                                    changed_rb3 |= ui.selectable_value(&mut rb3.shape, ColliderShape3D::Box, "Box").changed();
                                    changed_rb3 |= ui.selectable_value(&mut rb3.shape, ColliderShape3D::Sphere, "Sphere").changed();
                                    changed_rb3 |= ui.selectable_value(&mut rb3.shape, ColliderShape3D::Capsule, "Capsule").changed();
                                });
                        });
                        ui.horizontal(|ui| {
                            ui.label("Half");
                            changed_rb3 |= ui.add(egui::DragValue::new(&mut rb3.half_x).range(0.05..=200.0).speed(0.05)).changed();
                            changed_rb3 |= ui.add(egui::DragValue::new(&mut rb3.half_y).range(0.05..=200.0).speed(0.05)).changed();
                            changed_rb3 |= ui.add(egui::DragValue::new(&mut rb3.half_z).range(0.05..=200.0).speed(0.05)).changed();
                        });
                        ui.horizontal(|ui| {
                            ui.label("Rad");
                            changed_rb3 |= ui.add(egui::DragValue::new(&mut rb3.radius).range(0.05..=200.0).speed(0.05)).changed();
                            changed_rb3 |= ui.checkbox(&mut rb3.is_trigger, "Trigger").changed();
                            if ui.button("Remove RB3D").clicked() {
                                remove_rb3 = true;
                            }
                        });
                    });
                    if remove_rb3 {
                        let _ = self.engine.remove_rigidbody3d(ent.entity_ref());
                    } else if changed_rb3 {
                        let _ = self.engine.set_rigidbody3d(ent.entity_ref(), &rb3);
                    }
                } else if ui.button("+ Add RigidBody3D").clicked() {
                    let _ = self.engine.set_rigidbody3d(ent.entity_ref(), &RigidBody3DInfo::default());
                }

                if ui.button("Attach Active SFX Preset as AudioSource3D").clicked() {
                    if let Some(name) = self.sound_presets.get(self.sound_preset_idx as usize) {
                        let uri = format!("sfx:{name}");
                        let _ = self.engine.set_audio_source3d(
                            ent.entity_ref(),
                            &uri,
                            self.sound_volume,
                            self.sound_pitch,
                            45.0,
                            self.sound_seed,
                            self.sound_variation,
                            false,
                            true,
                            true,
                        );
                        self.status_banner = format!("Attached AudioSource3D ({uri})");
                    }
                }
            });

        // Central interactive 2D / 3D Scene Viewport (GPU-rendered by C++ D3D12 Renderer2D / Renderer3D when available)
        egui::CentralPanel::default().show(ui, |ui| {
            let vp_rect = ui.available_rect_before_wrap();
            let resp = ui.allocate_rect(vp_rect, egui::Sense::click_and_drag());
            let painter = ui.painter_at(vp_rect);
            painter.rect_filled(vp_rect, 0.0, egui::Color32::from_rgb(16, 20, 28));

            let vp_w = (vp_rect.width().round() as u32).clamp(64, 2560);
            let vp_h = (vp_rect.height().round() as u32).clamp(64, 1440);

            if self.viewport_mode == ViewportMode::Mode3D {
                if resp.dragged_by(egui::PointerButton::Secondary) {
                    let d = resp.drag_delta();
                    self.cam3d_yaw += d.x * 0.005;
                    self.cam3d_pitch = (self.cam3d_pitch - d.y * 0.005).clamp(-1.45, 1.45);
                }
                let fwd = [
                    self.cam3d_pitch.cos() * self.cam3d_yaw.sin(),
                    self.cam3d_pitch.sin(),
                    -self.cam3d_pitch.cos() * self.cam3d_yaw.cos(),
                ];
                let right = [self.cam3d_yaw.cos(), 0.0, self.cam3d_yaw.sin()];
                if resp.dragged_by(egui::PointerButton::Middle) {
                    let d = resp.drag_delta();
                    self.cam3d_pos[0] -= right[0] * d.x * 0.02;
                    self.cam3d_pos[2] -= right[2] * d.x * 0.02;
                    self.cam3d_pos[1] += d.y * 0.02;
                }
                if resp.hovered() {
                    let scroll = ui.input(|i| i.smooth_scroll_delta.y);
                    if scroll.abs() > 0.01 {
                        let step = scroll * 0.02;
                        self.cam3d_pos[0] += fwd[0] * step;
                        self.cam3d_pos[1] += fwd[1] * step;
                        self.cam3d_pos[2] += fwd[2] * step;
                    }
                }
                if !typing && (resp.hovered() || ui.input(|i| i.pointer.secondary_down())) {
                    let dt = (dt_ms * 0.001).clamp(0.001, 0.05);
                    let speed = 8.0 * dt;
                    ui.input(|i| {
                        if i.key_down(egui::Key::W) {
                            self.cam3d_pos[0] += fwd[0] * speed;
                            self.cam3d_pos[1] += fwd[1] * speed;
                            self.cam3d_pos[2] += fwd[2] * speed;
                        }
                        if i.key_down(egui::Key::S) {
                            self.cam3d_pos[0] -= fwd[0] * speed;
                            self.cam3d_pos[1] -= fwd[1] * speed;
                            self.cam3d_pos[2] -= fwd[2] * speed;
                        }
                        if i.key_down(egui::Key::D) {
                            self.cam3d_pos[0] += right[0] * speed;
                            self.cam3d_pos[2] += right[2] * speed;
                        }
                        if i.key_down(egui::Key::A) {
                            self.cam3d_pos[0] -= right[0] * speed;
                            self.cam3d_pos[2] -= right[2] * speed;
                        }
                        if i.key_down(egui::Key::E) {
                            self.cam3d_pos[1] += speed;
                        }
                        if i.key_down(egui::Key::Q) {
                            self.cam3d_pos[1] -= speed;
                        }
                    });
                }

                if resp.dragged_by(egui::PointerButton::Primary) && self.play_mode == PlayMode::Edit {
                    if let Some(sel) = self.selected_entity {
                        if let Some(ent) = self.entities.iter().find(|e| e.entity_ref() == sel).cloned() {
                            if let Some(mut tr3) = ent.transform3d {
                                let d = resp.drag_delta();
                                match self.gizmo {
                                    GizmoTool::Move => {
                                        tr3.position[0] += d.x * 0.025;
                                        tr3.position[1] -= d.y * 0.025;
                                    }
                                    GizmoTool::Rotate => {
                                        let half = d.x * 0.01;
                                        let qy = [0.0, half.sin(), 0.0, half.cos()];
                                        let a = qy;
                                        let b = tr3.rotation_quat;
                                        tr3.rotation_quat = [
                                            a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
                                            a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                                            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
                                            a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
                                        ];
                                    }
                                    GizmoTool::Scale => {
                                        let ds = d.x * 0.01;
                                        tr3.scale[0] = (tr3.scale[0] + ds).max(0.1);
                                        tr3.scale[1] = (tr3.scale[1] + ds).max(0.1);
                                        tr3.scale[2] = (tr3.scale[2] + ds).max(0.1);
                                    }
                                }
                                let _ = self.engine.set_transform3d(sel, &tr3);
                            }
                        }
                    }
                }

                let vp_key = ViewportCacheKey {
                    mode_tag: 3,
                    vp_w,
                    vp_h,
                    cam3d_bits: [
                        self.cam3d_pos[0].to_bits(),
                        self.cam3d_pos[1].to_bits(),
                        self.cam3d_pos[2].to_bits(),
                        self.cam3d_yaw.to_bits(),
                        self.cam3d_pitch.to_bits(),
                        self.cam3d_fov.to_bits(),
                    ],
                    cam2d_bits: [0, 0, 0],
                    show_physics_debug: self.show_physics_debug,
                    entities_digest: self.entities_digest,
                };
                let need_render = self.play_mode == PlayMode::Playing
                    || self.viewport_texture.is_none()
                    || self.last_vp_cache_key.as_ref() != Some(&vp_key);

                if need_render {
                    if let Ok(frame) = self.engine.render_viewport_3d(
                        vp_w,
                        vp_h,
                        self.cam3d_pos,
                        self.cam3d_yaw,
                        self.cam3d_pitch,
                        self.cam3d_fov,
                        self.show_physics_debug,
                    ) {
                        let color_img = egui::ColorImage::from_rgba_unmultiplied(
                            [frame.width as usize, frame.height as usize],
                            &frame.rgba,
                        );
                        match &mut self.viewport_texture {
                            Some(tex) => tex.set(color_img, egui::TextureOptions::LINEAR),
                            None => {
                                self.viewport_texture = Some(ctx.load_texture(
                                    "matrix_cpp_viewport",
                                    color_img,
                                    egui::TextureOptions::LINEAR,
                                ));
                            }
                        }
                        self.last_vp_cache_key = Some(vp_key);
                        self.gpu_viewport_active = true;
                    } else {
                        self.gpu_viewport_active = false;
                    }
                }
                if self.gpu_viewport_active {
                    if let Some(tex) = &self.viewport_texture {
                        painter.image(
                            tex.id(),
                            vp_rect,
                            egui::Rect::from_min_max(egui::pos2(0.0, 0.0), egui::pos2(1.0, 1.0)),
                            egui::Color32::WHITE,
                        );
                    }
                }

                painter.text(
                    vp_rect.left_top() + egui::vec2(10.0, 10.0),
                    egui::Align2::LEFT_TOP,
                    format!(
                        "3D Scene Viewport ({}) | Cam: ({:.1}, {:.1}, {:.1}) | Right-Drag: Look | WASD+QE: Fly",
                        if self.gpu_viewport_active { "D3D12 PBR" } else { "Fallback" },
                        self.cam3d_pos[0],
                        self.cam3d_pos[1],
                        self.cam3d_pos[2],
                    ),
                    egui::FontId::monospace(12.0),
                    egui::Color32::from_rgb(200, 215, 235),
                );
                return;
            }

            // Pan with middle or right mouse drag; zoom with scroll wheel
            if resp.dragged_by(egui::PointerButton::Middle)
                || resp.dragged_by(egui::PointerButton::Secondary)
            {
                self.cam_offset += resp.drag_delta();
            }
            if resp.hovered() {
                let scroll = ui.input(|i| i.smooth_scroll_delta.y);
                if scroll.abs() > 0.01 {
                    self.cam_zoom = (self.cam_zoom + scroll * 0.002).clamp(0.25, 4.0);
                }
            }

            let world_cam_x = -self.cam_offset.x / self.cam_zoom;
            let world_cam_y = -self.cam_offset.y / self.cam_zoom;

            let vp_key = ViewportCacheKey {
                mode_tag: 2,
                vp_w,
                vp_h,
                cam3d_bits: [0; 6],
                cam2d_bits: [
                    world_cam_x.to_bits(),
                    world_cam_y.to_bits(),
                    self.cam_zoom.to_bits(),
                ],
                show_physics_debug: self.show_physics_debug,
                entities_digest: self.entities_digest,
            };
            let need_render = self.play_mode == PlayMode::Playing
                || self.viewport_texture.is_none()
                || self.last_vp_cache_key.as_ref() != Some(&vp_key);

            if need_render {
                if let Ok(frame) = self.engine.render_viewport(
                    vp_w,
                    vp_h,
                    world_cam_x,
                    world_cam_y,
                    self.cam_zoom,
                    self.show_physics_debug,
                ) {
                    let color_img = egui::ColorImage::from_rgba_unmultiplied(
                        [frame.width as usize, frame.height as usize],
                        &frame.rgba,
                    );
                    match &mut self.viewport_texture {
                        Some(tex) => tex.set(color_img, egui::TextureOptions::NEAREST),
                        None => {
                            self.viewport_texture = Some(ctx.load_texture(
                                "matrix_cpp_viewport",
                                color_img,
                                egui::TextureOptions::NEAREST,
                            ));
                        }
                    }
                    self.last_vp_cache_key = Some(vp_key);
                    self.gpu_viewport_active = true;
                } else {
                    self.gpu_viewport_active = false;
                }
            }

            if self.gpu_viewport_active {
                if let Some(tex) = &self.viewport_texture {
                    painter.image(
                        tex.id(),
                        vp_rect,
                        egui::Rect::from_min_max(egui::pos2(0.0, 0.0), egui::pos2(1.0, 1.0)),
                        egui::Color32::WHITE,
                    );
                }
            } else {
                let center = vp_rect.center() + self.cam_offset;
                let step = (32.0 * self.cam_zoom).max(8.0);
                let grid_col = egui::Color32::from_rgba_unmultiplied(80, 100, 130, 40);
                let mut gx = center.x.rem_euclid(step) + vp_rect.left();
                while gx < vp_rect.right() {
                    painter.line_segment(
                        [egui::pos2(gx, vp_rect.top()), egui::pos2(gx, vp_rect.bottom())],
                        egui::Stroke::new(1.0, grid_col),
                    );
                    gx += step;
                }
                let mut gy = center.y.rem_euclid(step) + vp_rect.top();
                while gy < vp_rect.bottom() {
                    painter.line_segment(
                        [egui::pos2(vp_rect.left(), gy), egui::pos2(vp_rect.right(), gy)],
                        egui::Stroke::new(1.0, grid_col),
                    );
                    gy += step;
                }
                painter.line_segment(
                    [egui::pos2(vp_rect.left(), center.y), egui::pos2(vp_rect.right(), center.y)],
                    egui::Stroke::new(1.0, egui::Color32::from_rgb(180, 70, 70)),
                );
                painter.line_segment(
                    [egui::pos2(center.x, vp_rect.top()), egui::pos2(center.x, vp_rect.bottom())],
                    egui::Stroke::new(1.0, egui::Color32::from_rgb(70, 180, 90)),
                );
            }

            let center = vp_rect.center() + self.cam_offset;
            let mut sorted = self.entities.clone();
            sorted.sort_by_key(|e| e.layer);

            for e in &sorted {
                let sc_pos = egui::pos2(
                    center.x + e.world_pos_x * self.cam_zoom,
                    center.y + e.world_pos_y * self.cam_zoom,
                );
                let w = if e.has_sprite {
                    e.size_x * e.scale_x.abs() * self.cam_zoom
                } else {
                    18.0
                };
                let h = if e.has_sprite {
                    e.size_y * e.scale_y.abs() * self.cam_zoom
                } else {
                    18.0
                };
                let rect = egui::Rect::from_center_size(sc_pos, egui::vec2(w, h));

                if !self.gpu_viewport_active {
                    if e.has_sprite && e.visible {
                        let c = egui::Color32::from_rgba_unmultiplied(
                            (e.color[0].clamp(0.0, 1.0) * 255.0) as u8,
                            (e.color[1].clamp(0.0, 1.0) * 255.0) as u8,
                            (e.color[2].clamp(0.0, 1.0) * 255.0) as u8,
                            (e.color[3].clamp(0.0, 1.0) * 255.0) as u8,
                        );
                        painter.rect_filled(rect, 2.0, c);
                    } else {
                        painter.circle_stroke(sc_pos, 9.0, egui::Stroke::new(1.5, egui::Color32::GOLD));
                    }
                } else if !e.has_sprite {
                    painter.circle_stroke(sc_pos, 9.0, egui::Stroke::new(1.5, egui::Color32::GOLD));
                }

                if self.selected_entity == Some(e.entity_ref()) {
                    painter.rect_stroke(
                        rect.expand(3.0),
                        2.0,
                        egui::Stroke::new(2.0, egui::Color32::from_rgb(255, 200, 40)),
                        egui::StrokeKind::Outside,
                    );
                    painter.line_segment(
                        [sc_pos, sc_pos + egui::vec2(42.0, 0.0)],
                        egui::Stroke::new(2.5, egui::Color32::RED),
                    );
                    painter.line_segment(
                        [sc_pos, sc_pos + egui::vec2(0.0, -42.0)],
                        egui::Stroke::new(2.5, egui::Color32::GREEN),
                    );
                }
            }

            // Click selection & primary drag gizmo manipulation
            if resp.clicked_by(egui::PointerButton::Primary) {
                if let Some(pos) = resp.interact_pointer_pos() {
                    let mut picked = None;
                    for e in sorted.iter().rev() {
                        let sc_pos = egui::pos2(
                            center.x + e.world_pos_x * self.cam_zoom,
                            center.y + e.world_pos_y * self.cam_zoom,
                        );
                        let sz = if e.has_sprite {
                            egui::vec2(
                                e.size_x * e.scale_x.abs() * self.cam_zoom,
                                e.size_y * e.scale_y.abs() * self.cam_zoom,
                            )
                        } else {
                            egui::vec2(24.0, 24.0)
                        };
                        if egui::Rect::from_center_size(sc_pos, sz).contains(pos) {
                            picked = Some(e.entity_ref());
                            break;
                        }
                    }
                    self.selected_entity = picked;
                }
            } else if resp.dragged_by(egui::PointerButton::Primary) && self.play_mode == PlayMode::Edit {
                if let Some(sel) = self.selected_entity {
                    if let Some(ent) = self.entities.iter().find(|e| e.entity_ref() == sel).cloned() {
                        let d = resp.drag_delta() / self.cam_zoom;
                        match self.gizmo {
                            GizmoTool::Move => {
                                let nx = self.snap_val(ent.pos_x + d.x);
                                let ny = self.snap_val(ent.pos_y + d.y);
                                let _ = self.engine.set_transform(
                                    sel,
                                    nx,
                                    ny,
                                    ent.rotation_radians,
                                    ent.scale_x,
                                    ent.scale_y,
                                );
                            }
                            GizmoTool::Rotate => {
                                let _ = self.engine.set_transform(
                                    sel,
                                    ent.pos_x,
                                    ent.pos_y,
                                    ent.rotation_radians + d.x * 0.02,
                                    ent.scale_x,
                                    ent.scale_y,
                                );
                            }
                            GizmoTool::Scale => {
                                let _ = self.engine.set_transform(
                                    sel,
                                    ent.pos_x,
                                    ent.pos_y,
                                    ent.rotation_radians,
                                    (ent.scale_x + d.x * 0.02).max(0.1),
                                    (ent.scale_y - d.y * 0.02).max(0.1),
                                );
                            }
                        }
                    }
                }
            }

            // Viewport HUD overlay
            painter.text(
                vp_rect.left_top() + egui::vec2(10.0, 10.0),
                egui::Align2::LEFT_TOP,
                format!(
                    "Scene Viewport ({}) | Zoom: {:.2}x | Mode: {:?} | Middle-Drag: Pan | Scroll: Zoom",
                    if self.gpu_viewport_active { "C++ RHI GPU" } else { "Fallback 2D" },
                    self.cam_zoom,
                    self.play_mode
                ),
                egui::FontId::monospace(12.0),
                egui::Color32::from_rgb(200, 215, 235),
            );
        });

        // Command palette window
        if self.command_palette_open {
            egui::Window::new("Command Palette")
                .collapsible(false)
                .resizable(false)
                .anchor(egui::Align2::CENTER_TOP, egui::vec2(0.0, 60.0))
                .show(&ctx, |ui| {
                    ui.text_edit_singleline(&mut self.command_query);
                    if ui.button("Create Sprite Entity").clicked() {
                        if let Ok(ent) = self.engine.create_entity("CommandSprite", None) {
                            let _ = self.engine.set_sprite(ent, 48.0, 48.0, [0.95, 0.75, 0.25, 1.0], 1, true);
                            self.selected_entity = Some(ent);
                        }
                        self.command_palette_open = false;
                    }
                    if ui.button("Create 3D Cube Entity").clicked() {
                        if let Ok(ent) = self.engine.create_entity("CommandCube3D", None) {
                            let _ = self.engine.set_transform3d(ent, &Transform3DInfo::default());
                            let _ = self.engine.set_mesh3d(ent, &MeshRenderer3DInfo::default());
                            self.viewport_mode = ViewportMode::Mode3D;
                            self.selected_entity = Some(ent);
                        }
                        self.command_palette_open = false;
                    }
                    if ui.button("Load Sample Physics Scene").clicked() {
                        let _ = self.engine.load_sample_scene();
                        self.viewport_mode = ViewportMode::Mode2D;
                        self.refresh_entities();
                        self.command_palette_open = false;
                    }
                    if ui.button("Load Sample 3D PBR Scene").clicked() {
                        let _ = self.engine.load_sample_scene_3d();
                        self.viewport_mode = ViewportMode::Mode3D;
                        self.refresh_entities();
                        self.command_palette_open = false;
                    }
                    if ui.button("Toggle Play / Edit").clicked() {
                        let next = if self.play_mode == PlayMode::Playing {
                            PlayMode::Edit
                        } else {
                            PlayMode::Playing
                        };
                        let _ = self.engine.set_play_mode(next);
                        self.play_mode = next;
                        self.command_palette_open = false;
                    }
                    if ui.button("Close").clicked() {
                        self.command_palette_open = false;
                    }
                });
        }

        if self.play_mode == PlayMode::Playing {
            ctx.request_repaint();
        } else {
            ctx.request_repaint_after(std::time::Duration::from_millis(100));
        }
    }
}

fn main() -> ExitCode {
    let args: Vec<String> = env::args().collect();
    let headless = args.iter().any(|a| a == "--headless");
    let max_frames = args
        .windows(2)
        .find(|w| w[0] == "--frames")
        .and_then(|w| w[1].parse::<u64>().ok())
        .unwrap_or(if headless { 10 } else { 0 });

    let abi = abi_version();
    if !is_abi_compatible() {
        eprintln!(
            "Incompatible matrix_capi ABI v{}.{}.{}",
            abi.major, abi.minor, abi.patch
        );
        return ExitCode::FAILURE;
    }

    let console_logs: Arc<Mutex<VecDeque<ConsoleEntry>>> =
        Arc::new(Mutex::new(VecDeque::with_capacity(256)));
    let logs_sink = Arc::clone(&console_logs);
    let _ = set_log_callback(move |level, category, message| {
        if let Ok(mut q) = logs_sink.lock() {
            if q.len() >= 256 {
                q.pop_front();
            }
            q.push_back(ConsoleEntry {
                level,
                category: category.to_string(),
                message: message.to_string(),
            });
        }
    });

    let cfg = EngineConfig {
        app_name: "CREST Editor [Matrix 2D/3D]".to_string(),
        headless: true, // Matrix C++ runtime runs headless simulation backend; eframe hosts the CREST Editor OS window
        log_to_console: headless,
        log_level: LogLevel::Info,
        target_fps: 0,
        max_frames,
        ..Default::default()
    };

    let mut engine = match Engine::create(&cfg) {
        Ok(e) => e,
        Err(err) => {
            eprintln!("Failed to initialize Matrix Runtime from CREST Editor: {err}");
            return ExitCode::FAILURE;
        }
    };

    if headless {
        if engine.get_entities().map(|e| e.is_empty()).unwrap_or(true) {
            let _ = engine.load_sample_scene();
        }
        if let Err(err) = engine.run() {
            eprintln!("CREST Editor headless runtime error: {err}");
            return ExitCode::FAILURE;
        }
        let entities = engine.get_entities().unwrap_or_default();
        if let Ok(stats) = engine.stats() {
            println!(
                "CREST Editor session ended cleanly: frames={}, entities={}, elapsed={:.4}s",
                stats.total_frames,
                entities.len(),
                stats.elapsed_seconds
            );
        }
        let _ = clear_log_callback();
        return ExitCode::SUCCESS;
    }

    let native_options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title(format!("CREST Engine Editor v{}.{}.{} (Matrix Core & 2D/3D)", abi.major, abi.minor, abi.patch))
            .with_inner_size([1440.0, 900.0]),
        ..Default::default()
    };

    let res = eframe::run_native(
        "CREST Engine Editor",
        native_options,
        Box::new(move |_cc| Ok(Box::new(MatrixEditorApp::new(engine, console_logs)))),
    );
    let _ = clear_log_callback();
    if let Err(err) = res {
        eprintln!("CREST Editor UI error: {err}");
        return ExitCode::FAILURE;
    }
    ExitCode::SUCCESS
}
