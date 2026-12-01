#![forbid(unsafe_code)]

use matrix_project::{validate_safe_relative_path, ProjectError};
use std::collections::BTreeMap;
use std::fs;
use std::path::Path;

pub const MATRIXPACK_MAGIC: &[u8; 4] = b"MXPK";
pub const MATRIXPACK_VERSION: u32 = 1;

/// Stable 128-bit content/asset identifier.
#[derive(Debug, Copy, Clone, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct AssetId(pub u128);

impl AssetId {
    pub fn from_bytes(bytes: &[u8]) -> Self {
        const FNV_OFFSET_1: u64 = 0xcbf29ce484222325;
        const FNV_PRIME_1: u64 = 0x100000001b3;
        const FNV_OFFSET_2: u64 = 0x84222325cbf29ce4;
        const FNV_PRIME_2: u64 = 0x100000001b3;

        let mut h1 = FNV_OFFSET_1;
        let mut h2 = FNV_OFFSET_2;
        for (idx, &b) in bytes.iter().enumerate() {
            h1 ^= u64::from(b);
            h1 = h1.wrapping_mul(FNV_PRIME_1);
            h2 ^= u64::from(b).wrapping_add((idx as u64) & 0xff);
            h2 = h2.wrapping_mul(FNV_PRIME_2);
        }
        Self((u128::from(h1) << 64) | u128::from(h2))
    }

    pub fn to_hex(&self) -> String {
        format!("{:032x}", self.0)
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct AssetRecord {
    pub id: AssetId,
    pub relative_path: String,
    pub byte_size: u64,
    pub dependencies: Vec<AssetId>,
}

#[derive(Debug, Default)]
pub struct AssetDatabase {
    records: BTreeMap<AssetId, AssetRecord>,
    by_path: BTreeMap<String, AssetId>,
    raw_blobs: BTreeMap<AssetId, Vec<u8>>,
}

impl AssetDatabase {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn register_bytes(
        &mut self,
        relative_path: &str,
        bytes: &[u8],
    ) -> Result<AssetId, ProjectError> {
        let clean = validate_safe_relative_path(relative_path)?;
        let normalized = clean.to_string_lossy().replace('\\', "/");
        let id = AssetId::from_bytes(bytes);
        let record = AssetRecord {
            id,
            relative_path: normalized.clone(),
            byte_size: bytes.len() as u64,
            dependencies: Vec::new(),
        };
        self.by_path.insert(normalized, id);
        self.records.insert(id, record);
        self.raw_blobs.insert(id, bytes.to_vec());
        Ok(id)
    }

    pub fn scan_directory(&mut self, root: &Path) -> Result<usize, ProjectError> {
        if !root.exists() {
            return Ok(0);
        }
        let mut imported = 0usize;
        self.scan_recursive(root, root, &mut imported)?;
        Ok(imported)
    }

    fn scan_recursive(
        &mut self,
        base: &Path,
        dir: &Path,
        imported: &mut usize,
    ) -> Result<(), ProjectError> {
        let entries = fs::read_dir(dir).map_err(|e| ProjectError::Io(e.to_string()))?;
        for entry in entries {
            let entry = entry.map_err(|e| ProjectError::Io(e.to_string()))?;
            let path = entry.path();
            if path.is_dir() {
                self.scan_recursive(base, &path, imported)?;
            } else if path.is_file() {
                let rel = path
                    .strip_prefix(base)
                    .map_err(|e| ProjectError::Io(e.to_string()))?;
                let rel_str = rel.to_string_lossy().replace('\\', "/");
                let bytes = fs::read(&path).map_err(|e| ProjectError::Io(e.to_string()))?;
                self.register_bytes(&rel_str, &bytes)?;
                *imported += 1;
            }
        }
        Ok(())
    }

    pub fn pack_to_bytes(&self) -> Vec<u8> {
        let mut out = Vec::new();
        out.extend_from_slice(MATRIXPACK_MAGIC);
        out.extend_from_slice(&MATRIXPACK_VERSION.to_le_bytes());
        out.extend_from_slice(&(self.by_path.len() as u32).to_le_bytes());

        for (path, id) in &self.by_path {
            let blob = self.raw_blobs.get(id).map(Vec::as_slice).unwrap_or(&[]);
            out.extend_from_slice(&(path.len() as u32).to_le_bytes());
            out.extend_from_slice(path.as_bytes());
            out.extend_from_slice(&id.0.to_le_bytes());
            out.extend_from_slice(&(blob.len() as u64).to_le_bytes());
            out.extend_from_slice(blob);
        }
        out
    }

    pub fn unpack_from_bytes(bytes: &[u8]) -> Result<Self, ProjectError> {
        if bytes.len() < 12 || &bytes[0..4] != MATRIXPACK_MAGIC {
            return Err(ProjectError::Validation("Invalid .matrixpack header".to_string()));
        }
        let version = u32::from_le_bytes(bytes[4..8].try_into().unwrap());
        if version != MATRIXPACK_VERSION {
            return Err(ProjectError::Validation(format!(
                "Unsupported .matrixpack version {version}"
            )));
        }
        let count = u32::from_le_bytes(bytes[8..12].try_into().unwrap()) as usize;
        let mut pos = 12usize;
        let mut db = Self::new();
        for _ in 0..count {
            if pos + 4 > bytes.len() {
                return Err(ProjectError::Validation("Truncated pack entry path length".to_string()));
            }
            let path_len = u32::from_le_bytes(bytes[pos..pos + 4].try_into().unwrap()) as usize;
            pos += 4;
            if pos + path_len + 24 > bytes.len() {
                return Err(ProjectError::Validation("Truncated pack entry".to_string()));
            }
            let path = std::str::from_utf8(&bytes[pos..pos + path_len])
                .map_err(|_| ProjectError::Validation("Invalid UTF-8 path in pack".to_string()))?;
            pos += path_len;
            let expected_id = u128::from_le_bytes(bytes[pos..pos + 16].try_into().unwrap());
            pos += 16;
            let data_len = u64::from_le_bytes(bytes[pos..pos + 8].try_into().unwrap()) as usize;
            pos += 8;
            if pos + data_len > bytes.len() {
                return Err(ProjectError::Validation("Truncated pack payload".to_string()));
            }
            let payload = &bytes[pos..pos + data_len];
            let actual_id = AssetId::from_bytes(payload);
            if actual_id.0 != expected_id {
                return Err(ProjectError::Validation(format!(
                    "Corrupt .matrixpack entry '{path}': asset hash mismatch"
                )));
            }
            db.register_bytes(path, payload)?;
            pos += data_len;
        }
        Ok(db)
    }

    pub fn all_records(&self) -> Vec<&AssetRecord> {
        self.records.values().collect()
    }

    pub fn get(&self, id: AssetId) -> Option<&AssetRecord> {
        self.records.get(&id)
    }

    pub fn find_by_path(&self, relative_path: &str) -> Option<&AssetRecord> {
        let id = self.by_path.get(relative_path)?;
        self.records.get(id)
    }

    pub fn len(&self) -> usize {
        self.records.len()
    }

    pub fn is_empty(&self) -> bool {
        self.records.is_empty()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn registers_and_deduplicates_path_safely() {
        let mut db = AssetDatabase::new();
        let id = db
            .register_bytes("textures/hero.png", b"PNGDATA")
            .expect("valid relative asset path");
        assert_eq!(db.len(), 1);
        assert_eq!(db.find_by_path("textures/hero.png").unwrap().id, id);
        assert!(db.register_bytes("../outside.png", b"BAD").is_err());
    }

    #[test]
    fn matrixpack_round_trip() {
        let mut db = AssetDatabase::new();
        db.register_bytes("scenes/main.matrixscene", b"matrix_scene_version=1\n")
            .unwrap();
        db.register_bytes("textures/tile.tga", b"\x00\x01\x02\x03")
            .unwrap();
        let packed = db.pack_to_bytes();
        let unpacked = AssetDatabase::unpack_from_bytes(&packed).expect("unpack");
        assert_eq!(unpacked.len(), 2);
        assert!(unpacked.find_by_path("scenes/main.matrixscene").is_some());
        assert!(unpacked.find_by_path("textures/tile.tga").is_some());

        // Corrupt the final payload byte and verify checksum rejection
        let mut tampered = packed.clone();
        let last = tampered.len() - 1;
        tampered[last] ^= 0xff;
        assert!(
            AssetDatabase::unpack_from_bytes(&tampered).is_err(),
            "Tampered .matrixpack payload must fail hash check"
        );
    }
}
