#![forbid(unsafe_code)]

use std::collections::BTreeMap;
use std::fmt;

pub const DOCUMENT_FORMAT_VERSION: u32 = 1;
pub const MAX_DOCUMENT_BYTES: usize = 4 * 1024 * 1024; // 4 MiB defensive limit

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum SerializeError {
    TooLarge(usize),
    InvalidFormat(String),
    UnsupportedVersion(u32),
}

impl fmt::Display for SerializeError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::TooLarge(sz) => write!(f, "document exceeds max size ({sz} bytes)"),
            Self::InvalidFormat(msg) => write!(f, "invalid document format: {msg}"),
            Self::UnsupportedVersion(v) => write!(f, "unsupported document version: {v}"),
        }
    }
}

impl std::error::Error for SerializeError {}

/// Deterministic, human-readable, versioned key-value document used for `.matrixproject`
/// and Phase 1 metadata before full schema evolution.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct VersionedDocument {
    pub schema_version: u32,
    pub fields: BTreeMap<String, String>,
}

impl VersionedDocument {
    pub fn new(schema_version: u32) -> Self {
        Self {
            schema_version,
            fields: BTreeMap::new(),
        }
    }

    pub fn set(&mut self, key: impl Into<String>, value: impl Into<String>) {
        self.fields.insert(key.into(), value.into());
    }

    pub fn get(&self, key: &str) -> Option<&str> {
        self.fields.get(key).map(String::as_str)
    }

    pub fn to_text(&self) -> String {
        let mut out = format!("format_version={}\nschema_version={}\n", DOCUMENT_FORMAT_VERSION, self.schema_version);
        for (k, v) in &self.fields {
            let escaped = v.replace('\\', "\\\\").replace('\n', "\\n");
            out.push_str(k);
            out.push('=');
            out.push_str(&escaped);
            out.push('\n');
        }
        out
    }

    pub fn from_text(input: &str) -> Result<Self, SerializeError> {
        if input.len() > MAX_DOCUMENT_BYTES {
            return Err(SerializeError::TooLarge(input.len()));
        }

        let mut format_version: Option<u32> = None;
        let mut schema_version: Option<u32> = None;
        let mut fields = BTreeMap::new();

        for (idx, raw_line) in input.lines().enumerate() {
            let line = raw_line.trim();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            let Some((key, val)) = line.split_once('=') else {
                return Err(SerializeError::InvalidFormat(format!(
                    "line {}: missing '=' separator",
                    idx + 1
                )));
            };
            let key = key.trim();
            if key.is_empty() {
                return Err(SerializeError::InvalidFormat(format!(
                    "line {}: empty key",
                    idx + 1
                )));
            }
            match key {
                "format_version" => {
                    let v = val.trim().parse::<u32>().map_err(|_| {
                        SerializeError::InvalidFormat("invalid format_version".to_string())
                    })?;
                    if v != DOCUMENT_FORMAT_VERSION {
                        return Err(SerializeError::UnsupportedVersion(v));
                    }
                    format_version = Some(v);
                }
                "schema_version" => {
                    let v = val.trim().parse::<u32>().map_err(|_| {
                        SerializeError::InvalidFormat("invalid schema_version".to_string())
                    })?;
                    schema_version = Some(v);
                }
                _ => {
                    let unescaped = val.replace("\\n", "\n").replace("\\\\", "\\");
                    fields.insert(key.to_string(), unescaped);
                }
            }
        }

        if format_version.is_none() {
            return Err(SerializeError::InvalidFormat(
                "missing format_version".to_string(),
            ));
        }
        let schema_version = schema_version.ok_or_else(|| {
            SerializeError::InvalidFormat("missing schema_version".to_string())
        })?;

        Ok(Self {
            schema_version,
            fields,
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip_deterministic() {
        let mut doc = VersionedDocument::new(1);
        doc.set("name", "SampleGame");
        doc.set("entry_scene", "scenes/main.matrixscene");
        let text = doc.to_text();
        let parsed = VersionedDocument::from_text(&text).expect("valid document");
        assert_eq!(parsed, doc);
    }

    #[test]
    fn rejects_oversized_input() {
        let big = "a".repeat(MAX_DOCUMENT_BYTES + 1);
        assert!(matches!(
            VersionedDocument::from_text(&big),
            Err(SerializeError::TooLarge(_))
        ));
    }
}
