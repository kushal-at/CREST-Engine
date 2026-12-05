#![forbid(unsafe_code)]

use assetengine_core::combat::{
    CombatAtlas, generate_effect_atlas, generate_motion_atlas, generate_weapon_atlas,
};
use assetengine_core::scene::{
    Biome, Daytime, PROPS, Projection, PropKind, SceneDocument, SceneLayer, SceneSpec, TILES,
    Tile, find_path, generate_scene, render_scene, scene_atlas,
};
use assetengine_core::ui::{generate_ui, ui_catalog};
use assetengine_core::{
    Archetype, Engine as StoreEngine, SpriteMetadata, SpriteSpec, StructuredKind,
    generate_sprite_sheet, render_svg_to_png, validate as validate_svg,
};
use matrix_assets::AssetDatabase;
use matrix_project::{ProjectError, validate_safe_relative_path};
use serde::{Deserialize, Serialize};
use std::collections::BTreeSet;
use std::fmt::{self, Write as _};
use std::fs;
use std::path::{Path, PathBuf};
use uuid::Uuid;

pub use assetengine_core::combat::{
    CombatCatalog, EffectKind, MotionKind, WeaponKind, combat_catalog,
};
pub use assetengine_core::design::{GATES as UNSLOP_GATES, PROTOCOL as UNSLOP_PROTOCOL};
pub use assetengine_core::scene::{
    Biome as SceneBiome, Daytime as SceneDaytime, Projection as SceneProjection,
    PropKind as ScenePropKind, SceneActor, SceneProp, SceneSpec as GeneratorSceneSpec,
    Tile as SceneTile, TileOverride,
};
pub use assetengine_core::ui::{UiDefinition, UiSpec, UiState};
pub use assetengine_core::Archetype as SpriteArchetype;

#[derive(Debug)]
pub enum CrestAssetError {
    AssetEngine(assetengine_core::Error),
    Project(ProjectError),
    Io(std::io::Error),
    Json(serde_json::Error),
    Invalid(String),
}

impl fmt::Display for CrestAssetError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::AssetEngine(e) => write!(f, "{e}"),
            Self::Project(e) => write!(f, "{e}"),
            Self::Io(e) => write!(f, "{e}"),
            Self::Json(e) => write!(f, "{e}"),
            Self::Invalid(msg) => write!(f, "{msg}"),
        }
    }
}

impl std::error::Error for CrestAssetError {}

impl From<assetengine_core::Error> for CrestAssetError {
    fn from(v: assetengine_core::Error) -> Self {
        Self::AssetEngine(v)
    }
}
impl From<ProjectError> for CrestAssetError {
    fn from(v: ProjectError) -> Self {
        Self::Project(v)
    }
}
impl From<std::io::Error> for CrestAssetError {
    fn from(v: std::io::Error) -> Self {
        Self::Io(v)
    }
}
impl From<serde_json::Error> for CrestAssetError {
    fn from(v: serde_json::Error) -> Self {
        Self::Json(v)
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct WorkspaceMeta {
    project_id: Uuid,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SvgImportOutput {
    pub asset_id: Uuid,
    pub revision_id: Uuid,
    pub png_rel_path: String,
    pub png_abs_path: PathBuf,
    pub svg_rel_path: Option<String>,
    pub width: u32,
    pub height: u32,
    pub bytes: usize,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct GeneratedSpriteAsset {
    pub asset_id: Uuid,
    pub revision_id: Uuid,
    pub archetype: Archetype,
    pub frame_size: u32,
    pub png_rel_path: String,
    pub svg_rel_path: String,
    pub metadata_rel_path: String,
    pub sheet_width: u32,
    pub sheet_height: u32,
    pub first_frame_uv: [f32; 4],
    pub metadata: SpriteMetadata,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CombatAtlasRequest {
    Effects,
    Weapons,
    Motions(Archetype),
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct GeneratedAtlasAsset {
    pub asset_id: Uuid,
    pub revision_id: Uuid,
    pub png_rel_path: String,
    pub svg_rel_path: String,
    pub metadata_rel_path: String,
    pub dimensions: [u32; 2],
    pub pivot: [u32; 2],
    pub frame_count: usize,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct GeneratedUiAsset {
    pub asset_id: Uuid,
    pub revision_id: Uuid,
    pub png_rel_path: String,
    pub svg_rel_path: String,
    pub metadata_rel_path: String,
    pub definition: UiDefinition,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct GeneratedCrestScene {
    pub asset_id: Uuid,
    pub revision_id: Uuid,
    pub scene_rel_path: String,
    pub tiles_rel_path: String,
    pub tileset_rel_path: String,
    pub props_rel_path: String,
    pub composite_rel_path: String,
    pub columns: u32,
    pub rows: u32,
    pub tile_size: u32,
    pub tile_count: usize,
    pub entity_count: usize,
    pub spawn_world: [f32; 2],
    pub exit_world: [f32; 2],
    pub path_cells: Option<usize>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PackBuildReport {
    pub total_entries: usize,
    pub rasterized_svgs: usize,
    pub pack_bytes: usize,
    pub pack_path: PathBuf,
}

pub fn slugify(raw: &str) -> String {
    let mut out = String::new();
    let mut last_dash = false;
    for ch in raw.trim().chars() {
        if ch.is_ascii_alphanumeric() {
            out.push(ch.to_ascii_lowercase());
            last_dash = false;
        } else if (ch == '-' || ch == '_' || ch == ' ') && !out.is_empty() && !last_dash {
            out.push('_');
            last_dash = true;
        }
    }
    while out.ends_with('_') {
        out.pop();
    }
    if out.is_empty() {
        "asset".to_string()
    } else {
        out
    }
}

pub fn archetype_slug(archetype: Archetype) -> &'static str {
    match archetype {
        Archetype::Knight => "knight",
        Archetype::ElfRanger => "elf_ranger",
        Archetype::FireMage => "fire_mage",
        Archetype::DwarfGuardian => "dwarf_guardian",
        Archetype::OrcRogue => "orc_rogue",
    }
}

pub fn parse_archetype(s: &str) -> Result<Archetype, CrestAssetError> {
    match s.trim().to_ascii_lowercase().as_str() {
        "knight" => Ok(Archetype::Knight),
        "elf_ranger" | "elf" | "ranger" => Ok(Archetype::ElfRanger),
        "fire_mage" | "mage" => Ok(Archetype::FireMage),
        "dwarf_guardian" | "dwarf" => Ok(Archetype::DwarfGuardian),
        "orc_rogue" | "orc" => Ok(Archetype::OrcRogue),
        _ => Err(CrestAssetError::Invalid(format!(
            "Unknown archetype '{s}' (expected knight, elf_ranger, fire_mage, dwarf_guardian, orc_rogue)"
        ))),
    }
}

pub fn parse_biome(s: &str) -> Result<Biome, CrestAssetError> {
    match s.trim().to_ascii_lowercase().as_str() {
        "forest" => Ok(Biome::Forest),
        "desert" => Ok(Biome::Desert),
        "snow" => Ok(Biome::Snow),
        "volcanic" => Ok(Biome::Volcanic),
        _ => Err(CrestAssetError::Invalid(format!(
            "Unknown biome '{s}' (expected forest, desert, snow, volcanic)"
        ))),
    }
}

pub fn parse_projection(s: &str) -> Result<Projection, CrestAssetError> {
    match s.trim().to_ascii_lowercase().as_str() {
        "top_down" | "topdown" => Ok(Projection::TopDown),
        "side_view" | "sideview" => Ok(Projection::SideView),
        _ => Err(CrestAssetError::Invalid(format!(
            "Unknown projection '{s}' (expected top_down, side_view)"
        ))),
    }
}

pub fn parse_daytime(s: &str) -> Result<Daytime, CrestAssetError> {
    match s.trim().to_ascii_lowercase().as_str() {
        "dawn" => Ok(Daytime::Dawn),
        "day" => Ok(Daytime::Day),
        "dusk" => Ok(Daytime::Dusk),
        "night" => Ok(Daytime::Night),
        _ => Err(CrestAssetError::Invalid(format!(
            "Unknown daytime '{s}' (expected dawn, day, dusk, night)"
        ))),
    }
}

pub fn list_ui_catalog() -> Vec<UiDefinition> {
    ui_catalog()
}

pub fn png_dimensions(bytes: &[u8]) -> Option<(u32, u32)> {
    if bytes.len() < 24 || &bytes[0..8] != b"\x89PNG\r\n\x1a\n" {
        return None;
    }
    let w = u32::from_be_bytes([bytes[16], bytes[17], bytes[18], bytes[19]]);
    let h = u32::from_be_bytes([bytes[20], bytes[21], bytes[22], bytes[23]]);
    Some((w, h))
}

fn write_workspace_file(
    workspace_root: &Path,
    rel_path: &str,
    bytes: &[u8],
) -> Result<(String, PathBuf), CrestAssetError> {
    let clean = validate_safe_relative_path(rel_path)?;
    let normalized = clean.to_string_lossy().replace('\\', "/");
    let abs = workspace_root.join(&clean);
    if let Some(parent) = abs.parent() {
        fs::create_dir_all(parent)?;
    }
    fs::write(&abs, bytes)?;
    Ok((normalized, abs))
}

fn escape_quoted(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for ch in s.chars() {
        match ch {
            '\\' => out.push_str("\\\\"),
            '"' => out.push_str("\\\""),
            '\n' => out.push_str("\\n"),
            '\r' => {}
            _ => out.push(ch),
        }
    }
    out
}

fn tile_row_index(tile: Tile) -> usize {
    TILES.iter().position(|t| *t == tile).unwrap_or(0)
}

fn prop_index(kind: PropKind) -> usize {
    PROPS.iter().position(|p| *p == kind).unwrap_or(0)
}

fn is_prop_blocking(kind: PropKind) -> bool {
    matches!(
        kind,
        PropKind::Tree | PropKind::Rock | PropKind::House | PropKind::Ruins | PropKind::Crystal
    )
}

/// Bridge owning a dual-mode local `.assetengine` SQLite store for CREST workspaces.
///
/// Direct Rust calls (`CrestAssetStudio`) allow one-click Editor & CLI authoring,
/// rasterizing directly into CREST `assets/` & `scenes/` while persisting immutable
/// AssetEngine revision history. The `assetengine` binary/MCP server retains strict
/// UNSLOP brief & 14-gate enforcement separately.
pub struct CrestAssetStudio {
    workspace_root: PathBuf,
    store: StoreEngine,
    project_id: Uuid,
}

impl CrestAssetStudio {
    pub fn open(workspace_root: impl AsRef<Path>) -> Result<Self, CrestAssetError> {
        let workspace_root = workspace_root.as_ref().to_path_buf();
        fs::create_dir_all(&workspace_root)?;
        let store_dir = workspace_root.join(".assetengine");
        let store = StoreEngine::open(&store_dir)?;
        let meta_path = store_dir.join("crest-project.json");
        let project_id = if meta_path.is_file() {
            let txt = fs::read_to_string(&meta_path)?;
            let meta: WorkspaceMeta = serde_json::from_str(&txt)?;
            if store.project(meta.project_id).is_ok() {
                meta.project_id
            } else {
                let p = store.create_project("CREST Workspace")?;
                fs::write(
                    &meta_path,
                    serde_json::to_vec_pretty(&WorkspaceMeta { project_id: p.id })?,
                )?;
                p.id
            }
        } else {
            let p = store.create_project("CREST Workspace")?;
            fs::write(
                &meta_path,
                serde_json::to_vec_pretty(&WorkspaceMeta { project_id: p.id })?,
            )?;
            p.id
        };
        Ok(Self {
            workspace_root,
            store,
            project_id,
        })
    }

    pub fn workspace_root(&self) -> &Path {
        &self.workspace_root
    }

    pub fn project_id(&self) -> Uuid {
        self.project_id
    }

    pub fn store(&self) -> &StoreEngine {
        &self.store
    }

    pub fn store_mut(&mut self) -> &mut StoreEngine {
        &mut self.store
    }

    pub fn import_svg_source(
        &mut self,
        name: &str,
        svg_source: &str,
        rel_png_path: &str,
        also_save_svg: bool,
    ) -> Result<SvgImportOutput, CrestAssetError> {
        let validation = validate_svg(svg_source);
        if validation.status != "PASS" {
            let msg = validation
                .diagnostics
                .first()
                .map(|d| d.message.clone())
                .unwrap_or_else(|| "SVG validation failed".to_string());
            return Err(CrestAssetError::Invalid(msg));
        }
        let asset = self.store.create_asset(self.project_id, name, svg_source)?;
        let png = render_svg_to_png(svg_source)?;
        let (w, h) = png_dimensions(&png).unwrap_or((0, 0));
        let (png_rel, png_abs) = write_workspace_file(&self.workspace_root, rel_png_path, &png)?;
        let svg_rel = if also_save_svg {
            let mut p = PathBuf::from(&png_rel);
            p.set_extension("svg");
            let svg_rel_str = p.to_string_lossy().replace('\\', "/");
            let (norm, _) =
                write_workspace_file(&self.workspace_root, &svg_rel_str, svg_source.as_bytes())?;
            Some(norm)
        } else {
            None
        };
        Ok(SvgImportOutput {
            asset_id: asset.id,
            revision_id: asset.head,
            png_rel_path: png_rel,
            png_abs_path: png_abs,
            svg_rel_path: svg_rel,
            width: w,
            height: h,
            bytes: png.len(),
        })
    }

    pub fn import_svg_file(
        &mut self,
        svg_file: &Path,
        rel_png_path: Option<&str>,
        also_save_svg: bool,
    ) -> Result<SvgImportOutput, CrestAssetError> {
        let svg_source = fs::read_to_string(svg_file)?;
        let stem = svg_file
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or("imported_svg");
        let slug = slugify(stem);
        let default_rel = format!("assets/imported/{slug}.png");
        let target_rel = rel_png_path.unwrap_or(&default_rel);
        self.import_svg_source(stem, &svg_source, target_rel, also_save_svg)
    }

    pub fn generate_sprite_sheet(
        &mut self,
        name: Option<&str>,
        archetype: Archetype,
        frame_size: u32,
        rel_dir: &str,
    ) -> Result<GeneratedSpriteAsset, CrestAssetError> {
        let slug = name
            .map(slugify)
            .unwrap_or_else(|| format!("{}_{}", archetype_slug(archetype), frame_size));
        let label_name = name.unwrap_or(&slug);
        let sheet = generate_sprite_sheet(SpriteSpec {
            archetype,
            frame_size,
        })?;
        let asset = self
            .store
            .create_asset(self.project_id, label_name, &sheet.svg)?;
        let png = render_svg_to_png(&sheet.svg)?;
        let dir = rel_dir.trim_end_matches('/');
        let (png_rel, _) =
            write_workspace_file(&self.workspace_root, &format!("{dir}/{slug}.png"), &png)?;
        let (svg_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("{dir}/{slug}.svg"),
            sheet.svg.as_bytes(),
        )?;
        let meta_bytes = serde_json::to_vec_pretty(&sheet.metadata)?;
        let (meta_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("{dir}/{slug}.spritesheet.json"),
            &meta_bytes,
        )?;
        let u_step = 1.0f32 / sheet.metadata.columns.max(1) as f32;
        let v_step = 1.0f32 / sheet.metadata.rows.max(1) as f32;
        Ok(GeneratedSpriteAsset {
            asset_id: asset.id,
            revision_id: asset.head,
            archetype,
            frame_size,
            png_rel_path: png_rel,
            svg_rel_path: svg_rel,
            metadata_rel_path: meta_rel,
            sheet_width: sheet.metadata.sheet_width,
            sheet_height: sheet.metadata.sheet_height,
            first_frame_uv: [0.0, 0.0, u_step, v_step],
            metadata: sheet.metadata,
        })
    }

    pub fn generate_combat_atlas(
        &mut self,
        name: Option<&str>,
        kind: CombatAtlasRequest,
        rel_dir: &str,
    ) -> Result<GeneratedAtlasAsset, CrestAssetError> {
        let (default_slug, atlas): (String, CombatAtlas) = match kind {
            CombatAtlasRequest::Effects => ("combat_effects".into(), generate_effect_atlas()),
            CombatAtlasRequest::Weapons => ("combat_weapons".into(), generate_weapon_atlas()),
            CombatAtlasRequest::Motions(arch) => (
                format!("motions_{}", archetype_slug(arch)),
                generate_motion_atlas(arch),
            ),
        };
        let slug = name.map(slugify).unwrap_or(default_slug);
        let asset = self
            .store
            .create_asset(self.project_id, name.unwrap_or(&slug), &atlas.svg)?;
        let png = render_svg_to_png(&atlas.svg)?;
        let dir = rel_dir.trim_end_matches('/');
        let (png_rel, _) =
            write_workspace_file(&self.workspace_root, &format!("{dir}/{slug}.png"), &png)?;
        let (svg_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("{dir}/{slug}.svg"),
            atlas.svg.as_bytes(),
        )?;
        let meta = serde_json::json!({
            "schema_version": 1,
            "dimensions": atlas.dimensions,
            "pivot": atlas.pivot,
            "frames": atlas.frames,
        });
        let (meta_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("{dir}/{slug}.atlas.json"),
            &serde_json::to_vec_pretty(&meta)?,
        )?;
        Ok(GeneratedAtlasAsset {
            asset_id: asset.id,
            revision_id: asset.head,
            png_rel_path: png_rel,
            svg_rel_path: svg_rel,
            metadata_rel_path: meta_rel,
            dimensions: atlas.dimensions,
            pivot: atlas.pivot,
            frame_count: atlas.frames.len(),
        })
    }

    pub fn generate_ui_component(
        &mut self,
        name: Option<&str>,
        spec: UiSpec,
        rel_dir: &str,
    ) -> Result<GeneratedUiAsset, CrestAssetError> {
        let state_label = serde_json::to_value(spec.state)?;
        let state_str = state_label.as_str().unwrap_or("normal");
        let suffix = if spec.no_text { "_skin" } else { "" };
        let default_slug = format!("{}_{}{}", spec.component, state_str, suffix);
        let slug = name.map(slugify).unwrap_or(default_slug);
        let ui_asset = generate_ui(spec)?;
        let asset = self
            .store
            .create_asset(self.project_id, name.unwrap_or(&slug), &ui_asset.svg)?;
        let png = render_svg_to_png(&ui_asset.svg)?;
        let dir = rel_dir.trim_end_matches('/');
        let (png_rel, _) =
            write_workspace_file(&self.workspace_root, &format!("{dir}/{slug}.png"), &png)?;
        let (svg_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("{dir}/{slug}.svg"),
            ui_asset.svg.as_bytes(),
        )?;
        let (meta_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("{dir}/{slug}.ui.json"),
            &serde_json::to_vec_pretty(&ui_asset.definition)?,
        )?;
        Ok(GeneratedUiAsset {
            asset_id: asset.id,
            revision_id: asset.head,
            png_rel_path: png_rel,
            svg_rel_path: svg_rel,
            metadata_rel_path: meta_rel,
            definition: ui_asset.definition,
        })
    }

    pub fn generate_scene_to_crest(
        &mut self,
        name: &str,
        spec: SceneSpec,
        include_colliders: bool,
    ) -> Result<GeneratedCrestScene, CrestAssetError> {
        let slug = slugify(name);
        let scene: SceneDocument = generate_scene(spec.clone())?;
        let route = if scene.spec.projection == Projection::TopDown {
            find_path(&scene, scene.spawn, scene.exit)?
        } else {
            None
        };
        let asset = self.store.create_document(
            self.project_id,
            name,
            StructuredKind::Scene,
            serde_json::to_value(&scene)?,
        )?;

        let asset_base = format!("assets/generated/scenes/{slug}");
        let tiles_atlas = scene_atlas(scene.spec.biome, scene.spec.projection, false);
        let tiles_png = render_svg_to_png(&tiles_atlas.svg)?;
        let (tileset_rel, _) =
            write_workspace_file(&self.workspace_root, &format!("{asset_base}/tiles.png"), &tiles_png)?;

        let props_atlas = scene_atlas(scene.spec.biome, scene.spec.projection, true);
        let props_png = render_svg_to_png(&props_atlas.svg)?;
        let (props_rel, _) =
            write_workspace_file(&self.workspace_root, &format!("{asset_base}/props.png"), &props_png)?;

        let comp_svg = render_scene(&scene, SceneLayer::Composite)?;
        let comp_png = render_svg_to_png(&comp_svg)?;
        let (composite_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("{asset_base}/composite.png"),
            &comp_png,
        )?;

        let mut side_layers: Vec<(&'static str, String, i16)> = Vec::new();
        if scene.spec.projection == Projection::SideView {
            for (layer, lname, z_layer) in [
                (SceneLayer::Background, "background", -30i16),
                (SceneLayer::Far, "far", -25i16),
                (SceneLayer::Mid, "mid", -20i16),
            ] {
                let lsvg = render_scene(&scene, layer)?;
                let lpng = render_svg_to_png(&lsvg)?;
                let (lrel, _) = write_workspace_file(
                    &self.workspace_root,
                    &format!("{asset_base}/{lname}.png"),
                    &lpng,
                )?;
                side_layers.push((lname, lrel, z_layer));
            }
        }

        // Convert grid to centered CREST coordinates so camera (0,0) looks directly at scene center.
        let cols = scene.spec.columns as i32;
        let rows = scene.spec.rows as i32;
        let tile_sz = scene.spec.tile_size as f32;
        let origin_x = -((cols / 2) as f32) * tile_sz;
        let origin_y = -((rows / 2) as f32) * tile_sz;
        let scene_w = scene.spec.columns as f32 * tile_sz;
        let scene_h = scene.spec.rows as f32 * tile_sz;
        let center_x = origin_x + scene_w * 0.5;
        let center_y = origin_y + scene_h * 0.5;

        // Build .matrixtiles mapping non-Air cells to (row * 16 + mask + 1) inside 16x10 tiles.png.
        let mut tiles_text = String::new();
        writeln!(tiles_text, "matrix_tiles_version=1").unwrap();
        writeln!(tiles_text, "tile_size={},{}", scene.spec.tile_size, scene.spec.tile_size).unwrap();
        writeln!(tiles_text, "projection=0").unwrap();
        writeln!(tiles_text, "tileset={tileset_rel}").unwrap();
        writeln!(tiles_text, "tileset_grid=16,10").unwrap();

        let mut used_defs: BTreeSet<(u16, bool)> = BTreeSet::new();
        let mut tile_entries = String::new();
        let mut tile_count = 0usize;
        for y in 0..scene.spec.rows {
            for x in 0..scene.spec.columns {
                let cell = &scene.cells[(y * scene.spec.columns + x) as usize];
                if cell.tile == Tile::Air {
                    continue;
                }
                let row_idx = tile_row_index(cell.tile) as u16;
                let tid = row_idx * 16 + u16::from(cell.neighbor_mask) + 1;
                used_defs.insert((tid, cell.solid));
                let tx = x as i32 - (cols / 2);
                let ty = y as i32 - (rows / 2);
                writeln!(tile_entries, "t {tx} {ty} {tid}").unwrap();
                tile_count += 1;
            }
        }
        for (tid, solid) in used_defs {
            writeln!(
                tiles_text,
                "def {tid} {} 0 1 6 1 1 1 1",
                if solid { 1 } else { 0 }
            )
            .unwrap();
        }
        tiles_text.push_str(&tile_entries);

        let (tiles_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("scenes/{slug}.matrixtiles"),
            tiles_text.as_bytes(),
        )?;

        // Build .matrixscene entities (camera, parallax layers, cropped props, sprite-sheet actors, colliders).
        let mut entity_lines: Vec<String> = Vec::new();
        entity_lines.push(format!(
            "entity {} name=\"MainCamera\" parent=-1 pos=0,0 rot=0 scale=1,1 camera=1,1,0",
            entity_lines.len()
        ));

        for (lname, lrel, z_layer) in &side_layers {
            entity_lines.push(format!(
                "entity {} name=\"{}\" parent=-1 pos={center_x},{center_y} rot=0 scale=1,1 sprite={scene_w},{scene_h},1,1,1,1,{z_layer},1 tex=\"{}\"",
                entity_lines.len(),
                escape_quoted(&format!("Layer_{lname}")),
                escape_quoted(lrel)
            ));
        }

        let prop_scale = (tile_sz / 32.0) * 0.8;
        let prop_size = 128.0 * prop_scale;
        for (idx, p) in scene.props.iter().enumerate() {
            let p_idx = prop_index(p.kind);
            let u = (p_idx % 3) as f32 / 3.0;
            let v = (p_idx / 3) as f32 / 3.0;
            let uv_step = 1.0f32 / 3.0;
            let px = origin_x + (p.cell[0] as f32 + 0.5) * tile_sz;
            let bottom_y = origin_y + (p.cell[1] as f32 + 1.0) * tile_sz;
            let py = bottom_y - 0.375 * prop_size;
            let layer = 2 + (p.cell[1] as i16).min(20);
            let mut line = format!(
                "entity {} name=\"{}\" parent=-1 pos={px},{py} rot=0 scale=1,1 sprite={prop_size},{prop_size},1,1,1,1,{layer},1 tex=\"{}\" uv={u},{v},{uv_step},{uv_step}",
                entity_lines.len(),
                escape_quoted(&format!("Prop_{}_{}", idx, serde_json::to_value(p.kind)?.as_str().unwrap_or("prop"))),
                escape_quoted(&props_rel)
            );
            if include_colliders && scene.spec.projection == Projection::TopDown && is_prop_blocking(p.kind) {
                let half = tile_sz * 0.42;
                let _ = write!(line, " rb=0,0,1,0.5,0.2,0,{half},{half},{half},1,0");
            }
            entity_lines.push(line);
        }

        // Cache generated sprite sheets per archetype referenced by actors.
        let mut actor_sheet_rel: BTreeSet<String> = BTreeSet::new();
        let mut sheet_paths: std::collections::BTreeMap<&'static str, GeneratedSpriteAsset> =
            std::collections::BTreeMap::new();
        for a in &scene.actors {
            let arch_key = archetype_slug(a.archetype);
            if !actor_sheet_rel.contains(arch_key) {
                let sheet = self.generate_sprite_sheet(
                    Some(&format!("{arch_key}_128")),
                    a.archetype,
                    128,
                    "assets/generated/sprites",
                )?;
                actor_sheet_rel.insert(arch_key.to_string());
                sheet_paths.insert(arch_key, sheet);
            }
        }
        let actor_size = 128.0 * (tile_sz / 32.0) * 0.78;
        for (idx, a) in scene.actors.iter().enumerate() {
            let arch_key = archetype_slug(a.archetype);
            if let Some(sheet) = sheet_paths.get(arch_key) {
                let ax = origin_x + (a.cell[0] as f32 + 0.5) * tile_sz;
                let bottom_y = origin_y + (a.cell[1] as f32 + 1.0) * tile_sz;
                let ay = bottom_y - 0.3515625 * actor_size;
                let layer = 5 + (a.cell[1] as i16).min(20);
                let sx = if a.facing < 0 { -1.0f32 } else { 1.0f32 };
                let [u, v, uw, vh] = sheet.first_frame_uv;
                entity_lines.push(format!(
                    "entity {} name=\"{}\" parent=-1 pos={ax},{ay} rot=0 scale={sx},1 sprite={actor_size},{actor_size},1,1,1,1,{layer},1 tex=\"{}\" uv={u},{v},{uw},{vh}",
                    entity_lines.len(),
                    escape_quoted(&format!("Actor_{}_{}", idx, arch_key)),
                    escape_quoted(&sheet.png_rel_path),
                ));
            }
        }

        // Merge horizontal runs of solid terrain cells into invisible static Physics2D colliders.
        if include_colliders {
            for y in 0..scene.spec.rows {
                let mut x = 0;
                while x < scene.spec.columns {
                    let cell = &scene.cells[(y * scene.spec.columns + x) as usize];
                    if !cell.solid {
                        x += 1;
                        continue;
                    }
                    let start_x = x;
                    while x < scene.spec.columns
                        && scene.cells[(y * scene.spec.columns + x) as usize].solid
                    {
                        x += 1;
                    }
                    let run_len = (x - start_x) as f32;
                    let half_w = (run_len * tile_sz) * 0.5;
                    let half_h = tile_sz * 0.5;
                    let cx = origin_x + (start_x as f32 * tile_sz) + half_w;
                    let cy = origin_y + (y as f32 + 0.5) * tile_sz;
                    entity_lines.push(format!(
                        "entity {} name=\"Collider_{start_x}_{y}\" parent=-1 pos={cx},{cy} rot=0 scale=1,1 rb=0,0,1,0.5,0.2,0,{half_w},{half_h},{half_h},1,0",
                        entity_lines.len()
                    ));
                }
            }
        }

        let mut scene_text = String::new();
        writeln!(scene_text, "matrix_scene_version=1").unwrap();
        writeln!(scene_text, "scene_name=\"{}\"", escape_quoted(name)).unwrap();
        writeln!(scene_text, "entity_count={}", entity_lines.len()).unwrap();
        for l in &entity_lines {
            writeln!(scene_text, "{l}").unwrap();
        }
        let (scene_rel, _) = write_workspace_file(
            &self.workspace_root,
            &format!("scenes/{slug}.matrixscene"),
            scene_text.as_bytes(),
        )?;

        let spawn_world = [
            origin_x + (scene.spawn[0] as f32 + 0.5) * tile_sz,
            origin_y + (scene.spawn[1] as f32 + 0.5) * tile_sz,
        ];
        let exit_world = [
            origin_x + (scene.exit[0] as f32 + 0.5) * tile_sz,
            origin_y + (scene.exit[1] as f32 + 0.5) * tile_sz,
        ];

        Ok(GeneratedCrestScene {
            asset_id: asset.id,
            revision_id: asset.head,
            scene_rel_path: scene_rel,
            tiles_rel_path: tiles_rel,
            tileset_rel_path: tileset_rel,
            props_rel_path: props_rel,
            composite_rel_path: composite_rel,
            columns: scene.spec.columns,
            rows: scene.spec.rows,
            tile_size: scene.spec.tile_size,
            tile_count,
            entity_count: entity_lines.len(),
            spawn_world,
            exit_world,
            path_cells: route.map(|r| r.len()),
        })
    }
}

/// Scans `assets/`, `scenes/`, and `shaders/` inside `project_root`, optionally rasterizing any
/// standalone `.svg` files (whose `.png` sibling is not already packed) via AssetEngine's resvg pipeline,
/// and writes a checksummed `.matrixpack` archive.
pub fn pack_workspace_with_svgs(
    project_root: &Path,
    out_pack: &Path,
    rasterize_svgs: bool,
) -> Result<PackBuildReport, CrestAssetError> {
    let mut db = AssetDatabase::new();
    let mut svg_candidates: Vec<(String, Vec<u8>)> = Vec::new();

    for sub in ["assets", "scenes", "shaders"] {
        let dir = project_root.join(sub);
        if dir.exists() {
            collect_dir(project_root, &dir, &mut db, &mut svg_candidates)?;
        }
    }

    let mut rasterized_svgs = 0usize;
    if rasterize_svgs {
        for (rel_svg, raw) in svg_candidates {
            let mut p = PathBuf::from(&rel_svg);
            p.set_extension("png");
            let rel_png = p.to_string_lossy().replace('\\', "/");
            if db.find_by_path(&rel_png).is_none() {
                if let Ok(svg_str) = std::str::from_utf8(&raw) {
                    if let Ok(png_bytes) = render_svg_to_png(svg_str) {
                        db.register_bytes(&rel_png, &png_bytes)?;
                        rasterized_svgs += 1;
                    }
                }
            }
        }
    }

    let packed = db.pack_to_bytes();
    if let Some(parent) = out_pack.parent() {
        if !parent.as_os_str().is_empty() {
            fs::create_dir_all(parent)?;
        }
    }
    fs::write(out_pack, &packed)?;

    Ok(PackBuildReport {
        total_entries: db.len(),
        rasterized_svgs,
        pack_bytes: packed.len(),
        pack_path: out_pack.to_path_buf(),
    })
}

fn collect_dir(
    root: &Path,
    dir: &Path,
    db: &mut AssetDatabase,
    svg_candidates: &mut Vec<(String, Vec<u8>)>,
) -> Result<(), CrestAssetError> {
    for entry in fs::read_dir(dir)? {
        let entry = entry?;
        let path = entry.path();
        if path.is_dir() {
            collect_dir(root, &path, db, svg_candidates)?;
        } else if path.is_file() {
            let rel = path
                .strip_prefix(root)
                .map_err(|e| CrestAssetError::Invalid(e.to_string()))?;
            let rel_str = rel.to_string_lossy().replace('\\', "/");
            let bytes = fs::read(&path)?;
            if path
                .extension()
                .and_then(|s| s.to_str())
                .is_some_and(|e| e.eq_ignore_ascii_case("svg"))
            {
                svg_candidates.push((rel_str.clone(), bytes.clone()));
            }
            db.register_bytes(&rel_str, &bytes)?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    const SAMPLE_SVG: &str = r##"<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64"><rect x="4" y="4" width="56" height="56" rx="8" fill="#1b3a4b"/><circle cx="32" cy="32" r="14" fill="#ffc46b"/></svg>"##;

    #[test]
    fn svg_import_and_matrixpack_rasterization_work() {
        let tmp = tempfile::tempdir().unwrap();
        let mut studio = CrestAssetStudio::open(tmp.path()).unwrap();
        let out = studio
            .import_svg_source("Badge", SAMPLE_SVG, "assets/icons/badge.png", true)
            .unwrap();
        assert_eq!(out.width, 64);
        assert_eq!(out.height, 64);
        assert!(out.png_abs_path.is_file());

        // Standalone raw SVG without sibling PNG should auto-rasterize on pack_workspace_with_svgs
        fs::create_dir_all(tmp.path().join("assets/extra")).unwrap();
        fs::write(tmp.path().join("assets/extra/rune.svg"), SAMPLE_SVG).unwrap();

        let pack_out = tmp.path().join("dist/game.matrixpack");
        let report = pack_workspace_with_svgs(tmp.path(), &pack_out, true).unwrap();
        assert_eq!(report.rasterized_svgs, 1);

        let unpacked = AssetDatabase::unpack_from_bytes(&fs::read(&pack_out).unwrap()).unwrap();
        assert!(unpacked.find_by_path("assets/icons/badge.png").is_some());
        let rune_png = unpacked
            .find_by_path("assets/extra/rune.png")
            .expect("auto-rasterized SVG in pack");
        assert!(rune_png.byte_size > 8);

        // Disallowed executable SVG script must be rejected cleanly
        let bad = r#"<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><script>alert(1)</script></svg>"#;
        assert!(studio
            .import_svg_source("Bad", bad, "assets/bad.png", false)
            .is_err());
    }

    #[test]
    fn sprite_sheet_and_scene_convert_to_crest_formats() {
        let tmp = tempfile::tempdir().unwrap();
        let mut studio = CrestAssetStudio::open(tmp.path()).unwrap();

        let sprite = studio
            .generate_sprite_sheet(None, Archetype::Knight, 128, "assets/generated/sprites")
            .unwrap();
        assert_eq!(sprite.sheet_width, 1024);
        assert_eq!(sprite.sheet_height, 512);
        assert_eq!(sprite.first_frame_uv, [0.0, 0.0, 0.125, 0.25]);
        assert!(tmp.path().join(&sprite.png_rel_path).is_file());

        let spec = SceneSpec {
            projection: Projection::SideView,
            biome: Biome::Volcanic,
            seed: 42,
            columns: 24,
            rows: 16,
            tile_size: 32,
            density: 48,
            daytime: Daytime::Dusk,
            props: vec![],
            actors: vec![SceneActor {
                archetype: Archetype::FireMage,
                cell: [4, 6],
                facing: -1,
            }],
            overrides: vec![],
        };
        let scene_out = studio.generate_scene_to_crest("Caldera Keep", spec, true).unwrap();
        assert!(tmp.path().join(&scene_out.scene_rel_path).is_file());
        assert!(tmp.path().join(&scene_out.tiles_rel_path).is_file());
        assert!(tmp.path().join(&scene_out.tileset_rel_path).is_file());
        assert!(scene_out.tile_count > 0);

        let scene_txt = fs::read_to_string(tmp.path().join(&scene_out.scene_rel_path)).unwrap();
        assert!(scene_txt.contains("matrix_scene_version=1"));
        assert!(scene_txt.contains("uv=0,0,0.125,0.25"));
        assert!(scene_txt.contains("Layer_background"));

        let tiles_txt = fs::read_to_string(tmp.path().join(&scene_out.tiles_rel_path)).unwrap();
        assert!(tiles_txt.contains("tileset_grid=16,10"));
        assert!(tiles_txt.contains(&scene_out.tileset_rel_path));
    }
}
