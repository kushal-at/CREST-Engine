//! Seeded 2D tile terrain, scene composition and native export.
mod render;
use crate::{Archetype, Error, Result};
pub use render::{
    SceneAtlas, SceneLayer, export_scene, export_scene_preview, render_scene, scene_atlas,
};
use serde::{Deserialize, Serialize};
use std::collections::VecDeque;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Projection {
    TopDown,
    SideView,
}
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Biome {
    Forest,
    Desert,
    Snow,
    Volcanic,
}
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Daytime {
    Dawn,
    #[default]
    Day,
    Dusk,
    Night,
}
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Tile {
    Air,
    Grass,
    Sand,
    Snow,
    Ash,
    Water,
    Lava,
    Cliff,
    Path,
    Bridge,
}
pub const TILES: [Tile; 10] = [
    Tile::Air,
    Tile::Grass,
    Tile::Sand,
    Tile::Snow,
    Tile::Ash,
    Tile::Water,
    Tile::Lava,
    Tile::Cliff,
    Tile::Path,
    Tile::Bridge,
];
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum PropKind {
    Tree,
    Rock,
    Bush,
    House,
    Ruins,
    Campfire,
    Crystal,
    Chest,
    Flowers,
}
pub const PROPS: [PropKind; 9] = [
    PropKind::Tree,
    PropKind::Rock,
    PropKind::Bush,
    PropKind::House,
    PropKind::Ruins,
    PropKind::Campfire,
    PropKind::Crystal,
    PropKind::Chest,
    PropKind::Flowers,
];

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SceneProp {
    pub kind: PropKind,
    pub cell: [u32; 2],
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SceneActor {
    pub archetype: Archetype,
    pub cell: [u32; 2],
    #[serde(default = "right")]
    pub facing: i32,
}
fn right() -> i32 {
    1
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct TileOverride {
    pub cell: [u32; 2],
    pub tile: Tile,
}
fn columns() -> u32 {
    32
}
fn rows() -> u32 {
    20
}
fn size() -> u32 {
    32
}
fn density() -> u32 {
    64
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SceneSpec {
    pub projection: Projection,
    pub biome: Biome,
    pub seed: u32,
    #[serde(default = "columns")]
    pub columns: u32,
    #[serde(default = "rows")]
    pub rows: u32,
    #[serde(default = "size")]
    pub tile_size: u32,
    #[serde(default = "density")]
    pub density: u32,
    #[serde(default)]
    pub daytime: Daytime,
    #[serde(default)]
    pub props: Vec<SceneProp>,
    #[serde(default)]
    pub actors: Vec<SceneActor>,
    #[serde(default)]
    pub overrides: Vec<TileOverride>,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SceneCell {
    pub tile: Tile,
    pub elevation: u32,
    pub solid: bool,
    pub hazard: bool,
    pub neighbor_mask: u8,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SceneDocument {
    pub schema_version: u32,
    pub generator: String,
    pub spec: SceneSpec,
    pub dimensions: [u32; 2],
    pub cells: Vec<SceneCell>,
    pub surface: Vec<u32>,
    pub props: Vec<SceneProp>,
    pub actors: Vec<SceneActor>,
    pub spawn: [u32; 2],
    pub exit: [u32; 2],
    pub collision: Vec<bool>,
}

pub(crate) fn hash(seed: u32, x: u32, y: u32) -> u32 {
    let mut h = seed
        .wrapping_add(x.wrapping_mul(374761393))
        .wrapping_add(y.wrapping_mul(668265263));
    h = (h ^ (h >> 13)).wrapping_mul(1274126177);
    h ^ (h >> 16)
}
fn noise(seed: u32, x: u32, y: u32, scale: u32) -> u32 {
    let (a, b) = (x / scale, y / scale);
    let (fx, fy) = (x % scale, y % scale);
    let top = (hash(seed, a, b) % 256) * (scale - fx) + (hash(seed, a + 1, b) % 256) * fx;
    let bottom =
        (hash(seed, a, b + 1) % 256) * (scale - fx) + (hash(seed, a + 1, b + 1) % 256) * fx;
    (top * (scale - fy) + bottom * fy) / (scale * scale)
}
fn base(b: Biome) -> Tile {
    match b {
        Biome::Forest => Tile::Grass,
        Biome::Desert => Tile::Sand,
        Biome::Snow => Tile::Snow,
        Biome::Volcanic => Tile::Ash,
    }
}
pub(crate) fn liquid(b: Biome) -> Tile {
    if b == Biome::Volcanic {
        Tile::Lava
    } else {
        Tile::Water
    }
}
pub(crate) fn blocked(tile: Tile, p: Projection) -> bool {
    match p {
        Projection::TopDown => matches!(tile, Tile::Water | Tile::Lava | Tile::Cliff),
        Projection::SideView => !matches!(tile, Tile::Air | Tile::Water | Tile::Lava),
    }
}
pub(crate) fn prop_blocks(p: PropKind) -> bool {
    matches!(
        p,
        PropKind::Tree | PropKind::Rock | PropKind::House | PropKind::Ruins | PropKind::Crystal
    )
}
fn inside(cell: [u32; 2], s: &SceneSpec) -> bool {
    cell[0] < s.columns && cell[1] < s.rows
}

fn validate_spec(s: &SceneSpec) -> Result<()> {
    if !(16..=48).contains(&s.columns)
        || !(12..=32).contains(&s.rows)
        || ![32, 48].contains(&s.tile_size)
        || s.density > 128
        || s.props.len() > 64
        || s.actors.len() > 8
        || s.overrides.len() > 256
    {
        return Err(Error::Invalid("scene budgets: columns 16..48, rows 12..32, tile_size 32/48, density <=128, <=64 props, <=8 actors, <=256 overrides".into()));
    }
    if s.props.iter().any(|p| !inside(p.cell, s))
        || s.actors
            .iter()
            .any(|a| !inside(a.cell, s) || ![-1, 1].contains(&a.facing))
        || s.overrides.iter().any(|o| !inside(o.cell, s))
    {
        return Err(Error::Invalid(
            "scene cell/facing is outside valid bounds".into(),
        ));
    }
    Ok(())
}

pub fn generate_scene(spec: SceneSpec) -> Result<SceneDocument> {
    validate_spec(&spec)?;
    let (w, h) = (spec.columns, spec.rows);
    let mid = h / 2;
    let mut surface = vec![0; w as usize];
    if spec.projection == Projection::SideView {
        for x in 0..w {
            surface[x as usize] = h * 3 / 5 + noise(spec.seed, x, 0, 5) * h / 256 / 5;
        }
    }
    let mut cells = Vec::new();
    for y in 0..h {
        for x in 0..w {
            let elevation = (noise(spec.seed, x, y, 5) * 3 + noise(spec.seed ^ 777, x, y, 3)) / 4;
            let tile = match spec.projection {
                Projection::TopDown => {
                    let river = w / 2 + (noise(spec.seed ^ 44, 0, y, 6) * 5 / 256) - 2;
                    let lake =
                        (x as i32 - w as i32 / 4).pow(2) + (y as i32 - h as i32 / 3).pow(2) < 5;
                    let water = x.abs_diff(river) <= 1 || lake;
                    if y.abs_diff(mid) <= 1 {
                        if water { Tile::Bridge } else { Tile::Path }
                    } else if water {
                        liquid(spec.biome)
                    } else if elevation > 203 {
                        Tile::Cliff
                    } else {
                        base(spec.biome)
                    }
                }
                Projection::SideView => {
                    if x.abs_diff(w / 2) <= 2 {
                        surface[x as usize] = h - 2;
                        if y == h * 3 / 5 {
                            Tile::Bridge
                        } else if y >= h - 2 {
                            Tile::Cliff
                        } else if y >= h * 3 / 5 + 2 {
                            liquid(spec.biome)
                        } else {
                            Tile::Air
                        }
                    } else if y < surface[x as usize] {
                        Tile::Air
                    } else if y > surface[x as usize] + 1 {
                        Tile::Cliff
                    } else {
                        base(spec.biome)
                    }
                }
            };
            cells.push(SceneCell {
                tile,
                elevation,
                solid: blocked(tile, spec.projection),
                hazard: matches!(tile, Tile::Water | Tile::Lava),
                neighbor_mask: 0,
            });
        }
    }
    if spec.projection == Projection::SideView {
        for x in 4..8 {
            let y = surface[x as usize].saturating_sub(4);
            cells[(y * w + x) as usize].tile = Tile::Bridge;
        }
    }
    for o in &spec.overrides {
        cells[(o.cell[1] * w + o.cell[0]) as usize].tile = o.tile;
    }
    for y in 0..h {
        for x in 0..w {
            let i = (y * w + x) as usize;
            let tile = cells[i].tile;
            let mut mask = 0;
            for (dx, dy, bit) in [(0, -1, 1), (1, 0, 2), (0, 1, 4), (-1, 0, 8)] {
                let nx = x as i32 + dx;
                let ny = y as i32 + dy;
                if nx >= 0
                    && ny >= 0
                    && nx < w as i32
                    && ny < h as i32
                    && cells[(ny as u32 * w + nx as u32) as usize].tile == tile
                {
                    mask |= bit;
                }
            }
            cells[i].neighbor_mask = mask;
            cells[i].solid = blocked(tile, spec.projection);
            cells[i].hazard = matches!(tile, Tile::Water | Tile::Lava);
        }
    }
    let mut props = Vec::new();
    let desired = if spec.projection == Projection::SideView {
        spec.density.min(w / 2)
    } else {
        spec.density
    };
    for attempt in 0..desired * 30 {
        if props.len() >= desired as usize {
            break;
        }
        let n = hash(spec.seed ^ 999, attempt, 7);
        let x = 2 + n % (w - 4);
        let y = if spec.projection == Projection::TopDown {
            2 + hash(n, 4, 2) % (h - 4)
        } else {
            surface[x as usize].saturating_sub(1)
        };
        let tile = cells[(y * w + x) as usize].tile;
        if spec.projection == Projection::TopDown
            && (tile != base(spec.biome) || y.abs_diff(mid) <= 2)
            || spec.projection == Projection::SideView
                && (x.abs_diff(w / 2) <= 3 || tile != Tile::Air)
            || props.iter().any(|p: &SceneProp| p.cell == [x, y])
            || spec.props.iter().any(|p| p.cell == [x, y])
            || spec.actors.iter().any(|a| a.cell == [x, y])
        {
            continue;
        }
        let kind = match props.len() % 13 {
            0 => PropKind::House,
            1 => PropKind::Ruins,
            2 => PropKind::Chest,
            3 => PropKind::Campfire,
            4 => PropKind::Crystal,
            5 | 6 => PropKind::Rock,
            7 => PropKind::Flowers,
            8 => PropKind::Bush,
            _ => PropKind::Tree,
        };
        props.push(SceneProp { kind, cell: [x, y] });
    }
    for p in &spec.props {
        let i = (p.cell[1] * w + p.cell[0]) as usize;
        if cells[i].solid || cells[i].hazard {
            return Err(Error::Invalid(
                "manual props require a free land/air cell".into(),
            ));
        }
        props.retain(|old| old.cell != p.cell);
        props.push(p.clone());
    }
    let mut collision: Vec<_> = cells.iter().map(|c| c.solid || c.hazard).collect();
    if spec.projection == Projection::TopDown {
        for p in &props {
            if prop_blocks(p.kind) {
                collision[(p.cell[1] * w + p.cell[0]) as usize] = true;
            }
        }
    }
    for a in &spec.actors {
        if collision[(a.cell[1] * w + a.cell[0]) as usize] {
            return Err(Error::Invalid(
                "actor placed on a blocked/hazard cell".into(),
            ));
        }
    }
    let spawn = if spec.projection == Projection::TopDown {
        [1, mid]
    } else {
        [1, surface[1] - 1]
    };
    let exit = if spec.projection == Projection::TopDown {
        [w - 2, mid]
    } else {
        [w - 2, surface[(w - 2) as usize] - 1]
    };
    let scene = SceneDocument {
        schema_version: 1,
        generator: "assetengine.scene/v1".into(),
        dimensions: [w * spec.tile_size, h * spec.tile_size],
        surface,
        cells,
        props,
        actors: spec.actors.clone(),
        spec,
        spawn,
        exit,
        collision,
    };
    validate_scene(&scene)?;
    Ok(scene)
}

pub fn validate_scene(s: &SceneDocument) -> Result<()> {
    validate_spec(&s.spec)?;
    let n = (s.spec.columns * s.spec.rows) as usize;
    if s.schema_version != 1
        || s.generator != "assetengine.scene/v1"
        || s.dimensions
            != [
                s.spec.columns * s.spec.tile_size,
                s.spec.rows * s.spec.tile_size,
            ]
        || s.cells.len() != n
        || s.collision.len() != n
        || s.surface.len() != s.spec.columns as usize
        || s.surface.iter().any(|v| *v >= s.spec.rows)
        || s.props.len() > 192
        || s.actors.len() > 8
        || !inside(s.spawn, &s.spec)
        || !inside(s.exit, &s.spec)
    {
        return Err(Error::Invalid("invalid scene document shape/budget".into()));
    }
    if s.props.iter().any(|p| !inside(p.cell, &s.spec))
        || s.actors
            .iter()
            .any(|a| !inside(a.cell, &s.spec) || ![-1, 1].contains(&a.facing))
        || s.cells.iter().any(|c| {
            c.elevation > 255
                || c.neighbor_mask > 15
                || c.solid != blocked(c.tile, s.spec.projection)
                || c.hazard != matches!(c.tile, Tile::Water | Tile::Lava)
        })
    {
        return Err(Error::Invalid("invalid scene cell/placement data".into()));
    }
    let mut expected: Vec<_> = s.cells.iter().map(|c| c.solid || c.hazard).collect();
    if s.spec.projection == Projection::TopDown {
        for p in &s.props {
            if prop_blocks(p.kind) {
                expected[(p.cell[1] * s.spec.columns + p.cell[0]) as usize] = true;
            }
        }
    }
    if expected != s.collision {
        return Err(Error::Invalid(
            "scene collision does not match terrain/props".into(),
        ));
    }
    Ok(())
}

pub fn find_path(
    s: &SceneDocument,
    start: [u32; 2],
    end: [u32; 2],
) -> Result<Option<Vec<[u32; 2]>>> {
    validate_scene(s)?;
    if s.spec.projection != Projection::TopDown {
        return Err(Error::Invalid("grid paths support top_down; side-view platform navigation requires a physics-aware solver".into()));
    }
    if !inside(start, &s.spec) || !inside(end, &s.spec) {
        return Err(Error::Invalid("path endpoints outside scene".into()));
    }
    let w = s.spec.columns;
    let a = (start[1] * w + start[0]) as usize;
    let b = (end[1] * w + end[0]) as usize;
    if s.collision[a] || s.collision[b] {
        return Ok(None);
    }
    let mut parent = vec![usize::MAX; s.cells.len()];
    parent[a] = a;
    let mut queue = VecDeque::from([a]);
    while let Some(i) = queue.pop_front() {
        if i == b {
            break;
        }
        let x = i as u32 % w;
        let y = i as u32 / w;
        for (dx, dy) in [(1, 0), (0, 1), (-1, 0), (0, -1)] {
            let nx = x as i32 + dx;
            let ny = y as i32 + dy;
            if nx < 0 || ny < 0 || nx >= w as i32 || ny >= s.spec.rows as i32 {
                continue;
            }
            let j = (ny as u32 * w + nx as u32) as usize;
            if !s.collision[j] && parent[j] == usize::MAX {
                parent[j] = i;
                queue.push_back(j);
            }
        }
    }
    if parent[b] == usize::MAX {
        return Ok(None);
    }
    let mut path = vec![];
    let mut i = b;
    loop {
        path.push([i as u32 % w, i as u32 / w]);
        if i == a {
            break;
        }
        i = parent[i];
    }
    path.reverse();
    Ok(Some(path))
}
