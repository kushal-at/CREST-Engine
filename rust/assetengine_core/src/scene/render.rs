use super::*;
use crate::{Artifact, Engine, sprites::character_fragment, svg};
use std::fmt::Write;
use uuid::Uuid;

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum SceneLayer {
    #[default]
    Composite,
    Background,
    Far,
    Mid,
    Terrain,
    Objects,
    Actors,
}
pub struct SceneAtlas {
    pub svg: String,
    pub metadata: serde_json::Value,
}

fn palette(b: Biome) -> [&'static str; 8] {
    match b {
        Biome::Forest => [
            "#75a65d", "#83af66", "#427b52", "#285a43", "#95c6d8", "#4e9db6", "#bca67a", "#85694f",
        ],
        Biome::Desert => [
            "#dcb97d", "#e5c58c", "#9a9b54", "#5d7951", "#b5d8ce", "#65aaa9", "#c69870", "#996e54",
        ],
        Biome::Snow => [
            "#cfdee0", "#e4ece8", "#6a9a9f", "#406b79", "#acd2e0", "#719eb9", "#a1aeb0", "#647d89",
        ],
        Biome::Volcanic => [
            "#575c66", "#646976", "#765d70", "#463d55", "#ffbe6b", "#e06b4c", "#89766b", "#514c59",
        ],
    }
}
fn path(d: &str, fill: &str, stroke: &str) -> String {
    format!(
        "<path d=\"{d}\" fill=\"{fill}\" stroke=\"{stroke}\" stroke-width=\"1.5\" stroke-linejoin=\"round\"/>"
    )
}
fn line(d: &str, color: &str, width: f32) -> String {
    format!(
        "<path d=\"{d}\" fill=\"none\" stroke=\"{color}\" stroke-width=\"{width}\" stroke-linecap=\"round\"/>"
    )
}
fn ellipse(x: f32, y: f32, rx: f32, ry: f32, color: &str) -> String {
    format!("<ellipse cx=\"{x:.2}\" cy=\"{y:.2}\" rx=\"{rx:.2}\" ry=\"{ry:.2}\" fill=\"{color}\"/>")
}
fn root(w: u32, h: u32, body: &str) -> String {
    format!(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{w}\" height=\"{h}\" viewBox=\"0 0 {w} {h}\">{body}</svg>"
    )
}

fn tile_art(tile: Tile, mask: u8, b: Biome, variant: u32) -> String {
    if tile == Tile::Air {
        return String::new();
    }
    let p = palette(b);
    let color = match tile {
        Tile::Grass | Tile::Sand | Tile::Snow | Tile::Ash => p[variant.is_multiple_of(3) as usize],
        Tile::Water | Tile::Lava => p[5],
        Tile::Cliff => p[7],
        Tile::Path => p[6],
        Tile::Bridge => "#a27b50",
        Tile::Air => "none",
    };
    let mut s = format!("<rect width=\"32\" height=\"32\" fill=\"{color}\"/>");
    match tile {
        Tile::Water | Tile::Lava => {
            s += &line(
                &format!("M{} 10h10M{} 23h8", 3 + variant % 7, 14 - variant % 6),
                p[4],
                1.2,
            );
            for (bit, d) in [
                (1, "M0 1H32"),
                (2, "M31 0V32"),
                (4, "M0 31H32"),
                (8, "M1 0V32"),
            ] {
                if mask & bit == 0 {
                    s += &line(d, p[4], 2.);
                }
            }
        }
        Tile::Bridge => {
            for y in [2, 9, 16, 23, 30] {
                s += &line(&format!("M0 {y}H32"), "#684e3d", 1.5);
            }
            s += &line("M3 0V32M29 0V32", "#dec89c", 2.);
        }
        Tile::Cliff => {
            s += &line("M0 3H32M6 8 12 12V27M22 5 18 14 25 23", p[6], 1.);
        }
        Tile::Path => {
            s += &line("M4 6h5M19 23h7M7 27h2", p[7], 1.);
        }
        _ => {
            if variant.is_multiple_of(3) {
                s += &line("M8 22l-2-4M8 22l4-3M22 9l-1-3", p[2], 1.);
            } else {
                s += &ellipse(7., 12., 1., 0.8, p[1]);
                s += &ellipse(24., 25., 1.5, 0.8, p[1]);
            }
        }
    }
    s
}

fn prop_art(kind: PropKind, b: Biome, projection: Projection) -> String {
    let p = palette(b);
    let mut s = ellipse(0., -1., 20., 6., "#192a3330");
    match kind {
        PropKind::Tree => {
            s += &path("M-4 0-3-42H4L5 0Z", p[7], "#394c45");
            if b == Biome::Desert {
                s += &path(
                    "M0-36Q-31-62-33-37Q-17-48 0-36Q16-64 29-42Q13-47 0-36Q-13-73 4-69Q12-52 0-36Z",
                    p[2],
                    p[3],
                );
            } else if b == Biome::Volcanic {
                s += &line("M0-36-17-50-23-68M0-27 20-41 24-57M-17-50-8-59", p[7], 4.);
            } else if projection == Projection::SideView || b == Biome::Snow {
                for (y, w) in [(-18, 27), (-32, 23), (-45, 18)] {
                    s += &path(
                        &format!("M0 {} {} {y}Q0 {} {} {y}Z", y - 30, -w, y + 5, w),
                        p[2],
                        p[3],
                    );
                    if b == Biome::Snow {
                        s += &path(
                            &format!(
                                "M0 {} {} {}Q0 {} {} {}Z",
                                y - 30,
                                -w / 2,
                                y - 10,
                                y - 4,
                                w / 2,
                                y - 10
                            ),
                            "#edf3ed",
                            "#b8d0d0",
                        );
                    }
                }
            } else {
                for (x, y, rx, ry) in [
                    (-17., -39., 19., 20.),
                    (16., -43., 19., 19.),
                    (0., -57., 23., 22.),
                ] {
                    s += &ellipse(x, y, rx + 2., ry + 2., p[3]);
                    s += &ellipse(x - 1., y - 3., rx, ry, p[2]);
                    s += &ellipse(x - 4., y - 8., rx * 0.55, ry * 0.45, p[0]);
                }
            }
        }
        PropKind::Rock => {
            s += &path("M-21-3-17-21-3-30 16-20 24-4 10 3-10 1Z", p[6], p[7]);
            s += &path("M-17-21-3-30 1-14-9-7Z", p[1], p[6]);
            s += &line("M1-14 16-20M1-14 11-3", p[7], 1.5);
        }
        PropKind::Bush => {
            s += &ellipse(-10., -10., 13., 11., p[3]);
            s += &ellipse(8., -13., 16., 14., p[2]);
            s += &ellipse(-3., -18., 12., 10., p[0]);
        }
        PropKind::House => {
            s += &path(
                "M-27-4V-45H25V-4L0 3Z",
                if b == Biome::Snow {
                    "#c0c5bc"
                } else {
                    "#d8bf8b"
                },
                p[7],
            );
            s += &path(
                "M-34-43-4-70 34-42 26-36-4-53-26-36Z",
                if b == Biome::Snow {
                    "#f0efdf"
                } else if b == Biome::Volcanic {
                    "#82566a"
                } else {
                    "#a7604e"
                },
                p[7],
            );
            s += &path("M-5 1V-23Q3-32 10-23V-2Z", "#72513f", p[7]);
            s += &path("M-22-31H-11V-17H-22ZM14-30H22V-18H14Z", "#f8db87", p[7]);
            s += &line("M-17-30V-18M-22-24H-11", p[7], 1.);
            s += &path("M15-52V-70H23V-47Z", p[6], p[7]);
        }
        PropKind::Ruins => {
            for x in [-19, 15] {
                s += &path(&format!("M{x} 0V-47l8-5 5 4V0Z"), p[6], p[7]);
            }
            s += &path(
                "M-25-44-26-55-8-66 11-61 30-49 27-40 9-51-8-53Z",
                p[6],
                p[7],
            );
            s += &line("M-11-59-5-54-8-47M20-49 17-43", p[7], 2.);
        }
        PropKind::Campfire => {
            s += &line("M-14-2 13-13M-12-13 15-2", "#7e5b43", 6.);
            s += &path(
                "M-9-10Q-19-23-3-42L1-28 7-34Q24-13 8-7Q0-3-9-10Z",
                "#ec8651",
                "#b95e4c",
            );
            s += &ellipse(0., -17., 5., 10., "#ffe6a4");
        }
        PropKind::Crystal => {
            s += &path(
                "M-14-6-22-24-12-36-7-28-2-57 11-43 10-22 20-29 25-11 8 2Z",
                if b == Biome::Volcanic {
                    "#fcb16f"
                } else {
                    "#90d9dc"
                },
                p[7],
            );
            s += &line("M-2-57 3-26 8 2M-12-36-10-14", "#e4f8dd", 2.);
        }
        PropKind::Chest => {
            s += &path("M-19 0V-18Q-17-31 0-31Q18-31 20-18V0Z", "#a5794e", p[7]);
            s += &line("M-18-14H19M-10-26V-1M11-26V-1", "#ebc986", 3.);
            s += &path("M-3-17H4V-8H-3Z", "#e8d592", p[7]);
        }
        PropKind::Flowers => {
            for (x, y) in [(-11., -7.), (0., -14.), (11., -6.)] {
                s += &line(&format!("M{x} 0V{y}"), p[3], 2.);
                s += &ellipse(
                    x,
                    y,
                    4.,
                    4.,
                    if b == Biome::Snow {
                        "#a3a3d2"
                    } else {
                        "#f6d695"
                    },
                );
                s += &ellipse(x, y, 1.5, 1.5, "#fff4c9");
            }
        }
    }
    s
}

fn sky(s: &SceneDocument) -> String {
    let (w, h) = (s.dimensions[0], s.dimensions[1]);
    let (a, b, sun) = match s.spec.daytime {
        Daytime::Dawn => ("#a899c1", "#f1c49c", "#ffe1af"),
        Daytime::Day => ("#7bb9d0", "#dce3bc", "#fff1bc"),
        Daytime::Dusk => ("#6c729d", "#d4a29b", "#ffd1a3"),
        Daytime::Night => ("#182840", "#465971", "#d9e5d5"),
    };
    let mut out = format!(
        "<defs><linearGradient id=\"sky\" x2=\"0\" y2=\"1\"><stop offset=\"0\" stop-color=\"{a}\"/><stop offset=\"1\" stop-color=\"{b}\"/></linearGradient></defs><rect width=\"{w}\" height=\"{h}\" fill=\"url(#sky)\"/>"
    );
    out += &ellipse(w as f32 * 0.78, h as f32 * 0.19, 32., 32., sun);
    if s.spec.daytime == Daytime::Night {
        for i in 0..45 {
            let n = hash(s.spec.seed, i, 99);
            out += &ellipse(
                (n % w) as f32,
                (hash(n, 4, 9) % (h / 2)) as f32,
                1.,
                1.,
                "#ecedda",
            );
        }
    } else {
        for i in 0..4 {
            let x = (hash(s.spec.seed, i, 123) % w) as f32;
            let y = 45. + i as f32 * 23.;
            out += &ellipse(x, y, 50., 8., "#f7ebd45c");
        }
    }
    out
}
fn ridges(s: &SceneDocument, far: bool) -> String {
    let (w, h) = (s.dimensions[0], s.dimensions[1]);
    let mut d = format!("M0 {h}");
    let mut snow = String::new();
    for i in 0..=16 {
        let x = i * w / 16;
        let level = if far { h / 4 } else { h * 2 / 5 };
        let y = level + hash(s.spec.seed, i, if far { 3 } else { 4 }) % (h / 5);
        write!(d, "L{x} {y}").unwrap();
        if far && s.spec.biome == Biome::Snow && i % 2 == 0 {
            snow += &path(
                &format!(
                    "M{} {} {x} {y} {} {} {} {}Z",
                    x.saturating_sub(25),
                    y + 28,
                    x + 26,
                    y + 28,
                    x + 7,
                    y + 18
                ),
                "#d8e5df",
                "none",
            );
        }
    }
    write!(d, "L{w} {h}Z").unwrap();
    let p = palette(s.spec.biome);
    path(&d, if far { p[3] } else { p[2] }, "none") + &snow
}
fn terrain(s: &SceneDocument) -> String {
    let mut out = String::new();
    let size = s.spec.tile_size;
    let scale = size as f32 / 32.;
    for y in 0..s.spec.rows {
        for x in 0..s.spec.columns {
            let c = &s.cells[(y * s.spec.columns + x) as usize];
            if c.tile == Tile::Air {
                continue;
            }
            write!(
                out,
                "<g transform=\"translate({} {}) scale({scale})\">{}</g>",
                x * size,
                y * size,
                tile_art(
                    c.tile,
                    c.neighbor_mask,
                    s.spec.biome,
                    hash(s.spec.seed, x, y)
                )
            )
            .unwrap();
            if s.spec.projection == Projection::SideView
                && y == s.surface[x as usize]
                && c.tile == base(s.spec.biome)
            {
                write!(
                    out,
                    "<path d=\"M{} {}h{size}\" stroke=\"{}\" stroke-width=\"5\"/>",
                    x * size,
                    y * size,
                    palette(s.spec.biome)[2]
                )
                .unwrap();
            }
        }
    }
    out
}
fn placements(s: &SceneDocument, props: bool, actors: bool) -> String {
    let mut objects = Vec::new();
    let size = s.spec.tile_size;
    let scale = size as f32 / 32.;
    if props {
        for p in &s.props {
            let x = p.cell[0] * size + size / 2;
            let y = (p.cell[1] + 1) * size;
            objects.push((
                y,
                x,
                format!(
                    "<g transform=\"translate({x} {y}) scale({})\">{}</g>",
                    scale * 0.8,
                    prop_art(p.kind, s.spec.biome, s.spec.projection)
                ),
            ));
        }
    }
    if actors {
        for a in &s.actors {
            let x = a.cell[0] * size + size / 2;
            let y = (a.cell[1] + 1) * size;
            objects.push((
                y,
                x,
                format!(
                    "<g transform=\"translate({x} {y}) scale({} {})\">{}</g>",
                    scale * 0.65 * a.facing as f32,
                    scale * 0.65,
                    character_fragment(a.archetype, 0, 0)
                ),
            ));
        }
    }
    objects.sort_by_key(|v| (v.0, v.1));
    objects.into_iter().map(|v| v.2).collect()
}

pub fn render_scene(s: &SceneDocument, layer: SceneLayer) -> Result<String> {
    validate_scene(s)?;
    if s.spec.projection == Projection::TopDown
        && matches!(
            layer,
            SceneLayer::Background | SceneLayer::Far | SceneLayer::Mid
        )
    {
        return Err(Error::Invalid(
            "background/far/mid parallax layers apply to side_view scenes".into(),
        ));
    }
    let mut body = String::new();
    if s.spec.projection == Projection::SideView {
        if matches!(layer, SceneLayer::Composite | SceneLayer::Background) {
            body += &sky(s);
        }
        if matches!(layer, SceneLayer::Composite | SceneLayer::Far) {
            body += &ridges(s, true);
        }
        if matches!(layer, SceneLayer::Composite | SceneLayer::Mid) {
            body += &ridges(s, false);
        }
    }
    if matches!(layer, SceneLayer::Composite | SceneLayer::Terrain) {
        body += &terrain(s);
    }
    if matches!(
        layer,
        SceneLayer::Composite | SceneLayer::Objects | SceneLayer::Actors
    ) {
        body += &placements(s, layer != SceneLayer::Actors, layer != SceneLayer::Objects);
    }
    Ok(root(s.dimensions[0], s.dimensions[1], &body))
}

pub fn scene_atlas(biome: Biome, projection: Projection, props: bool) -> SceneAtlas {
    let mut body = String::new();
    let mut frames = Vec::new();
    if props {
        for (i, kind) in PROPS.into_iter().enumerate() {
            let x = i as u32 % 3 * 128;
            let y = i as u32 / 3 * 128;
            write!(
                body,
                "<g transform=\"translate({} {})\">{}</g>",
                x + 64,
                y + 112,
                prop_art(kind, biome, projection)
            )
            .unwrap();
            frames.push(serde_json::json!({"kind":kind,"rect":[x,y,128,128],"pivot":[64,112],"blocks_top_down":prop_blocks(kind)}));
        }
    } else {
        for (row, tile) in TILES.into_iter().enumerate() {
            for mask in 0..16 {
                let x = mask * 32;
                let y = row as u32 * 32;
                write!(
                    body,
                    "<g transform=\"translate({x} {y})\">{}</g>",
                    tile_art(tile, mask as u8, biome, 0)
                )
                .unwrap();
                frames.push(serde_json::json!({"tile":tile,"neighbor_mask":mask,"rect":[x,y,32,32],"solid":blocked(tile,projection),"hazard":matches!(tile,Tile::Water|Tile::Lava)}));
            }
        }
    }
    let dimensions = if props { [384, 384] } else { [512, 320] };
    SceneAtlas {
        svg: root(dimensions[0], dimensions[1], &body),
        metadata: serde_json::json!({"schema_version":1,"biome":biome,"projection":projection,"dimensions":dimensions,"frames":frames,"neighbor_bits":{"north":1,"east":2,"south":4,"west":8}}),
    }
}

pub fn export_scene(engine: &Engine, asset: Uuid, revision: Option<Uuid>) -> Result<Vec<Artifact>> {
    let revision = engine.document(asset, revision)?.id;
    engine.require_design_review(asset, Some(revision))?;
    let mut artifacts = export_scene_preview(engine, asset, Some(revision))?;
    for a in &mut artifacts {
        a.quality_state = "REVIEWED".into();
    }
    Ok(artifacts)
}

pub fn export_scene_preview(
    engine: &Engine,
    asset: Uuid,
    revision: Option<Uuid>,
) -> Result<Vec<Artifact>> {
    let doc = engine.document(asset, revision)?;
    let s: SceneDocument = serde_json::from_value(doc.content)?;
    validate_scene(&s)?;
    let mut artifacts = vec![engine.write_artifact(
        doc.id,
        "json",
        "application/json",
        &serde_json::to_vec_pretty(&s)?,
    )?];
    let mut layers = vec![
        SceneLayer::Composite,
        SceneLayer::Terrain,
        SceneLayer::Objects,
        SceneLayer::Actors,
    ];
    if s.spec.projection == Projection::SideView {
        layers.extend([SceneLayer::Background, SceneLayer::Far, SceneLayer::Mid]);
    }
    for layer in layers {
        let source = render_scene(&s, layer)?;
        let name = serde_json::to_value(layer)?.as_str().unwrap().to_owned();
        artifacts.push(engine.write_artifact(
            doc.id,
            &format!("{name}.svg"),
            "image/svg+xml",
            source.as_bytes(),
        )?);
        artifacts.push(engine.write_artifact(
            doc.id,
            &format!("{name}.png"),
            "image/png",
            &svg::render(&source)?,
        )?);
    }
    let atlas = scene_atlas(s.spec.biome, s.spec.projection, false);
    artifacts.push(engine.write_artifact(
        doc.id,
        "tiles.svg",
        "image/svg+xml",
        atlas.svg.as_bytes(),
    )?);
    artifacts.push(engine.write_artifact(
        doc.id,
        "tiles.png",
        "image/png",
        &svg::render(&atlas.svg)?,
    )?);
    artifacts.push(engine.write_artifact(
        doc.id,
        "tiles.json",
        "application/json",
        &serde_json::to_vec_pretty(&atlas.metadata)?,
    )?);
    let csv = s
        .collision
        .chunks(s.spec.columns as usize)
        .map(|r| {
            r.iter()
                .map(|b| if *b { "1" } else { "0" })
                .collect::<Vec<_>>()
                .join(",")
        })
        .collect::<Vec<_>>()
        .join("\n");
    artifacts.push(engine.write_artifact(doc.id, "collision.csv", "text/csv", csv.as_bytes())?);
    Ok(artifacts)
}
