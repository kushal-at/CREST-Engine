#![forbid(unsafe_code)]

use matrix_serializer::{SerializeError, VersionedDocument};
use std::fmt;
use std::fs;
use std::path::{Component, Path, PathBuf};

pub const PROJECT_SCHEMA_VERSION: u32 = 1;
pub const PROJECT_FILE_EXTENSION: &str = "matrixproject";

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ProjectError {
    Io(String),
    Serialize(SerializeError),
    Validation(String),
}

impl fmt::Display for ProjectError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Io(msg) => write!(f, "I/O error: {msg}"),
            Self::Serialize(err) => write!(f, "serialization error: {err}"),
            Self::Validation(msg) => write!(f, "project validation error: {msg}"),
        }
    }
}

impl std::error::Error for ProjectError {}

impl From<SerializeError> for ProjectError {
    fn from(value: SerializeError) -> Self {
        Self::Serialize(value)
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ProjectManifest {
    pub schema_version: u32,
    pub name: String,
    pub engine_version: String,
    pub entry_scene: String,
    pub assets_dir: String,
}

impl ProjectManifest {
    pub fn new(name: impl Into<String>) -> Self {
        Self {
            schema_version: PROJECT_SCHEMA_VERSION,
            name: name.into(),
            engine_version: "0.1.0".to_string(),
            entry_scene: "scenes/main.matrixscene".to_string(),
            assets_dir: "assets".to_string(),
        }
    }

    pub fn validate(&self) -> Result<(), ProjectError> {
        if self.schema_version != PROJECT_SCHEMA_VERSION {
            return Err(ProjectError::Validation(format!(
                "unsupported project schema version {}",
                self.schema_version
            )));
        }
        if self.name.trim().is_empty() {
            return Err(ProjectError::Validation(
                "project name must not be empty".to_string(),
            ));
        }
        validate_safe_relative_path(&self.entry_scene)?;
        validate_safe_relative_path(&self.assets_dir)?;
        Ok(())
    }

    pub fn save_to_file(&self, path: &Path) -> Result<(), ProjectError> {
        self.validate()?;
        let mut doc = VersionedDocument::new(self.schema_version);
        doc.set("name", self.name.clone());
        doc.set("engine_version", self.engine_version.clone());
        doc.set("entry_scene", self.entry_scene.clone());
        doc.set("assets_dir", self.assets_dir.clone());
        if let Some(parent) = path.parent() {
            if !parent.as_os_str().is_empty() {
                fs::create_dir_all(parent).map_err(|e| ProjectError::Io(e.to_string()))?;
            }
        }
        fs::write(path, doc.to_text()).map_err(|e| ProjectError::Io(e.to_string()))
    }

    pub fn load_from_file(path: &Path) -> Result<Self, ProjectError> {
        let text = fs::read_to_string(path).map_err(|e| ProjectError::Io(e.to_string()))?;
        let doc = VersionedDocument::from_text(&text)?;
        let manifest = Self {
            schema_version: doc.schema_version,
            name: doc
                .get("name")
                .ok_or_else(|| ProjectError::Validation("missing 'name'".to_string()))?
                .to_string(),
            engine_version: doc.get("engine_version").unwrap_or("0.1.0").to_string(),
            entry_scene: doc
                .get("entry_scene")
                .ok_or_else(|| ProjectError::Validation("missing 'entry_scene'".to_string()))?
                .to_string(),
            assets_dir: doc.get("assets_dir").unwrap_or("assets").to_string(),
        };
        manifest.validate()?;
        Ok(manifest)
    }
}

/// Validates that `relative` is a safe, relative path with no `..`, root, or drive prefix.
pub fn validate_safe_relative_path(relative: &str) -> Result<PathBuf, ProjectError> {
    let trimmed = relative.trim();
    if trimmed.is_empty() {
        return Err(ProjectError::Validation("path must not be empty".to_string()));
    }
    let bytes = trimmed.as_bytes();
    if bytes.starts_with(b"/")
        || bytes.starts_with(b"\\")
        || (bytes.len() >= 2 && bytes[0].is_ascii_alphabetic() && bytes[1] == b':')
    {
        return Err(ProjectError::Validation(format!(
            "absolute paths and drive prefixes are not permitted: {relative}"
        )));
    }
    let candidate = Path::new(trimmed);
    if candidate.is_absolute() {
        return Err(ProjectError::Validation(format!(
            "absolute paths are not permitted: {relative}"
        )));
    }
    let mut clean = PathBuf::new();
    for segment in trimmed.split(['/', '\\']) {
        if segment.is_empty() || segment == "." {
            continue;
        }
        if segment == ".." {
            return Err(ProjectError::Validation(format!(
                "path traversal or rooted component rejected: {relative}"
            )));
        }
        clean.push(segment);
    }
    for comp in candidate.components() {
        match comp {
            Component::Normal(_) | Component::CurDir => {}
            Component::ParentDir | Component::RootDir | Component::Prefix(_) => {
                return Err(ProjectError::Validation(format!(
                    "path traversal or rooted component rejected: {relative}"
                )));
            }
        }
    }
    if clean.as_os_str().is_empty() {
        return Err(ProjectError::Validation("path resolved to empty".to_string()));
    }
    Ok(clean)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rejects_path_traversal() {
        assert!(validate_safe_relative_path("../secret.txt").is_err());
        assert!(validate_safe_relative_path("assets/../../etc/passwd").is_err());
        assert!(validate_safe_relative_path("C:\\Windows\\System32").is_err());
        assert!(validate_safe_relative_path("assets/textures/player.png").is_ok());
    }

    #[test]
    fn manifest_round_trip() {
        let dir = std::env::temp_dir().join("matrix_project_test");
        let file = dir.join("demo.matrixproject");
        let manifest = ProjectManifest::new("DemoProject");
        manifest.save_to_file(&file).expect("save manifest");
        let loaded = ProjectManifest::load_from_file(&file).expect("load manifest");
        assert_eq!(manifest, loaded);
        let _ = fs::remove_dir_all(&dir);
    }
}
