use crate::{Error, Result};
use resvg::{tiny_skia, usvg};
use serde::{Deserialize, Serialize};

pub const MAX_SOURCE: usize = 1024 * 1024;
const MAX_PIXELS: u64 = 4_194_304;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SvgInfo {
    pub width: u32,
    pub height: u32,
    pub nodes: usize,
    pub source_bytes: usize,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Diagnostic {
    pub check: String,
    pub status: String,
    pub message: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Validation {
    pub status: String,
    pub diagnostics: Vec<Diagnostic>,
    pub info: Option<SvgInfo>,
}

pub(crate) fn parse(source: &str) -> Result<(usvg::Tree, SvgInfo)> {
    if source.len() > MAX_SOURCE {
        return Err(Error::Invalid("SVG exceeds 1 MiB source budget".into()));
    }
    let doc =
        roxmltree::Document::parse(source).map_err(|e| Error::Invalid(format!("SVG XML: {e}")))?;
    let root = doc.root_element();
    if root.tag_name().name() != "svg"
        || root.tag_name().namespace() != Some("http://www.w3.org/2000/svg")
    {
        return Err(Error::Invalid(
            "root must be SVG with the SVG namespace".into(),
        ));
    }
    // A deliberately small static-vector language, not a permissive HTML/SVG sanitizer.
    const TAGS: &[&str] = &[
        "svg",
        "g",
        "defs",
        "path",
        "rect",
        "circle",
        "ellipse",
        "line",
        "polyline",
        "polygon",
        "linearGradient",
        "radialGradient",
        "stop",
        "clipPath",
        "title",
        "desc",
    ];
    const ATTRS: &[&str] = &[
        "id",
        "width",
        "height",
        "viewBox",
        "preserveAspectRatio",
        "x",
        "y",
        "x1",
        "x2",
        "y1",
        "y2",
        "cx",
        "cy",
        "r",
        "rx",
        "ry",
        "d",
        "points",
        "fill",
        "fill-rule",
        "fill-opacity",
        "stroke",
        "stroke-width",
        "stroke-opacity",
        "stroke-linecap",
        "stroke-linejoin",
        "stroke-miterlimit",
        "stroke-dasharray",
        "stroke-dashoffset",
        "opacity",
        "transform",
        "offset",
        "stop-color",
        "stop-opacity",
        "gradientUnits",
        "gradientTransform",
        "spreadMethod",
        "fx",
        "fy",
        "fr",
        "clip-path",
        "clip-rule",
        "clipPathUnits",
        "version",
        "role",
        "aria-label",
    ];
    let mut nodes = 0;
    for node in doc.descendants() {
        nodes += 1;
        if nodes > 10_000 || node.ancestors().count() > 64 {
            return Err(Error::Invalid("SVG node/depth budget exceeded".into()));
        }
        if node.is_pi() {
            return Err(Error::Invalid(
                "processing instructions are unsupported".into(),
            ));
        }
        if !node.is_element() {
            continue;
        }
        if node.tag_name().namespace() != Some("http://www.w3.org/2000/svg")
            || !TAGS.contains(&node.tag_name().name())
        {
            return Err(Error::Invalid(format!(
                "unsupported SVG element: {}",
                node.tag_name().name()
            )));
        }
        for attr in node.attributes() {
            if attr.namespace().is_some() || !ATTRS.contains(&attr.name()) {
                return Err(Error::Invalid(format!(
                    "unsupported SVG attribute: {}",
                    attr.name()
                )));
            }
            let val = attr.value().to_ascii_lowercase();
            if val.contains('\\') || val.contains("/*") {
                return Err(Error::Invalid(
                    "CSS escapes and comments are unsupported".into(),
                ));
            }
            if val.contains("url") {
                let val = val.trim();
                let local = val.strip_prefix("url(#").and_then(|v| v.strip_suffix(')'));
                if !local.is_some_and(|id| {
                    !id.is_empty()
                        && id
                            .chars()
                            .all(|c| c.is_ascii_alphanumeric() || c == '-' || c == '_')
                }) {
                    return Err(Error::Invalid(
                        "only local url(#id) references are supported".into(),
                    ));
                }
            }
        }
    }
    let tree = usvg::Tree::from_str(source, &usvg::Options::default())
        .map_err(|e| Error::Invalid(format!("SVG renderer: {e}")))?;
    let size = tree.size().to_int_size();
    let (width, height) = (size.width(), size.height());
    if width > 4096 || height > 4096 || u64::from(width) * u64::from(height) > MAX_PIXELS {
        return Err(Error::Invalid(
            "SVG exceeds dimension (4096) or pixel (4194304) budget".into(),
        ));
    }
    Ok((
        tree,
        SvgInfo {
            width,
            height,
            nodes,
            source_bytes: source.len(),
        },
    ))
}

pub fn validate(source: &str) -> Validation {
    match parse(source) {
        Ok((_, info)) => Validation {
            status: "PASS".into(),
            diagnostics: vec![
                Diagnostic {
                    check: "static_svg".into(),
                    status: "PASS".into(),
                    message:
                        "XML, restricted SVG policy, renderer parsing and resource budgets passed"
                            .into(),
                },
                Diagnostic {
                    check: "visual_quality".into(),
                    status: "NOT_EVALUATED".into(),
                    message: "No subjective visual evaluator is configured".into(),
                },
            ],
            info: Some(info),
        },
        Err(e) => Validation {
            status: "FAIL".into(),
            diagnostics: vec![Diagnostic {
                check: "static_svg".into(),
                status: "FAIL".into(),
                message: e.to_string(),
            }],
            info: None,
        },
    }
}

pub fn render(source: &str) -> Result<Vec<u8>> {
    let (tree, info) = parse(source)?;
    let mut pixmap = tiny_skia::Pixmap::new(info.width, info.height)
        .ok_or_else(|| Error::Invalid("unable to allocate preview".into()))?;
    resvg::render(
        &tree,
        tiny_skia::Transform::identity(),
        &mut pixmap.as_mut(),
    );
    pixmap
        .encode_png()
        .map_err(|e| Error::Invalid(format!("PNG encoding: {e}")))
}
