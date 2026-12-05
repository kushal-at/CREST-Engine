//! Headless AssetEngine application services shared by all transports.
pub mod combat;
pub mod design;
mod documents;
mod jobs;
pub mod scene;
mod sprites;
mod store;
mod svg;
pub mod ui;

pub use documents::{DocumentRevision, StructuredKind};
pub use jobs::{Job, JobFailure, JobKind, JobLease, JobState};
use serde::{Deserialize, Serialize};
pub use sprites::{Archetype, SpriteMetadata, SpriteSheet, SpriteSpec, generate_sprite_sheet};
pub use store::Engine;
pub use svg::{Diagnostic, SvgInfo, Validation, render as render_svg_to_png, validate};
use uuid::Uuid;

pub type Result<T> = std::result::Result<T, Error>;

#[derive(Debug, thiserror::Error)]
pub enum Error {
    #[error("design policy: {0}")]
    DesignPolicy(String),
    #[error("invalid input: {0}")]
    Invalid(String),
    #[error("not found: {0}")]
    NotFound(String),
    #[error("revision conflict: expected {expected}, current {current}")]
    Conflict { expected: Uuid, current: Uuid },
    #[error("storage error: {0}")]
    Storage(#[from] rusqlite::Error),
    #[error("I/O error: {0}")]
    Io(#[from] std::io::Error),
    #[error("serialization error: {0}")]
    Json(#[from] serde_json::Error),
}

impl Error {
    pub fn code(&self) -> &'static str {
        match self {
            Self::DesignPolicy(_) => "DESIGN_POLICY_REQUIRED",
            Self::Invalid(_) => "INVALID_INPUT",
            Self::NotFound(_) => "NOT_FOUND",
            Self::Conflict { .. } => "REVISION_CONFLICT",
            Self::Storage(_) => "STORAGE_ERROR",
            Self::Io(_) => "IO_ERROR",
            Self::Json(_) => "SERIALIZATION_ERROR",
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Project {
    pub id: Uuid,
    pub name: String,
    pub created_at_ms: i64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Revision {
    pub schema_version: u32,
    pub id: Uuid,
    pub asset_id: Uuid,
    pub parent: Option<Uuid>,
    pub sha256: String,
    pub message: String,
    pub created_at_ms: i64,
    pub svg: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Asset {
    pub id: Uuid,
    pub project_id: Uuid,
    pub name: String,
    pub asset_type: String,
    pub head: Uuid,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Artifact {
    #[serde(default = "draft_quality")]
    pub quality_state: String,
    pub revision_id: Uuid,
    pub path: String,
    pub media_type: String,
    pub sha256: String,
    pub bytes: usize,
}
fn draft_quality() -> String {
    "DRAFT_NOT_APPROVED".into()
}

pub(crate) fn digest(bytes: &[u8]) -> String {
    use sha2::{Digest, Sha256};
    format!("{:x}", Sha256::digest(bytes))
}

pub(crate) fn now() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis()
        .min(i64::MAX as u128) as i64
}

pub(crate) fn label(value: &str) -> Result<()> {
    if value.trim().is_empty() || value.len() > 256 || value.chars().any(char::is_control) {
        return Err(Error::Invalid(
            "name/message must be 1..256 bytes without controls".into(),
        ));
    }
    Ok(())
}
