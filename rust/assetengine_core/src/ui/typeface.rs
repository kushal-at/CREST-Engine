use std::{collections::BTreeMap, fmt::Write, sync::OnceLock};
use ttf_parser::{Face, OutlineBuilder};

pub const FONT: &[u8] = include_bytes!("../../../../assets/ui/shooter-ui/fonts/Rajdhani-SemiBold.ttf");
struct Outline(String);
impl OutlineBuilder for Outline {
    fn move_to(&mut self, x: f32, y: f32) {
        write!(self.0, "M{x} {}", -y).unwrap();
    }
    fn line_to(&mut self, x: f32, y: f32) {
        write!(self.0, "L{x} {}", -y).unwrap();
    }
    fn quad_to(&mut self, x: f32, y: f32, x1: f32, y1: f32) {
        write!(self.0, "Q{x} {} {x1} {}", -y, -y1).unwrap();
    }
    fn curve_to(&mut self, x: f32, y: f32, x1: f32, y1: f32, x2: f32, y2: f32) {
        write!(self.0, "C{x} {} {x1} {} {x2} {}", -y, -y1, -y2).unwrap();
    }
    fn close(&mut self) {
        self.0.push('Z');
    }
}
type GlyphCache = (f32, BTreeMap<char, (String, f32)>);
fn glyphs() -> &'static GlyphCache {
    static GLYPHS: OnceLock<GlyphCache> = OnceLock::new();
    GLYPHS.get_or_init(|| {
        let face = Face::parse(FONT, 0).expect("bundled licensed font");
        let mut glyphs = BTreeMap::new();
        for byte in 32u8..127 {
            let c = byte as char;
            if let Some(g) = face.glyph_index(c) {
                let mut path = Outline(String::new());
                face.outline_glyph(g, &mut path);
                glyphs.insert(c, (path.0, face.glyph_hor_advance(g).unwrap_or(500) as f32));
            }
        }
        (face.units_per_em() as f32, glyphs)
    })
}
pub fn width(text: &str, size: f32) -> f32 {
    let (units, map) = glyphs();
    text.chars()
        .map(|c| map.get(&c).map_or(0., |v| v.1) * size / units)
        .sum()
}
pub fn text(x: f32, y: f32, size: f32, value: &str, color: &str) -> String {
    let (units, map) = glyphs();
    let scale = size / units;
    let mut out = String::new();
    let mut cursor = x;
    for c in value.chars() {
        if let Some((path, advance)) = map.get(&c) {
            if !path.is_empty() {
                write!(out,"<path transform=\"translate({cursor:.2} {y:.2}) scale({scale:.6})\" d=\"{path}\" fill=\"{color}\"/>").unwrap();
            }
            cursor += advance * scale;
        }
    }
    out
}
