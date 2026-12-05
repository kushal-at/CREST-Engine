use crate::{Asset, Engine, Error, Result, digest, label, now};
use rusqlite::params;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use uuid::Uuid;

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum StructuredKind {
    CombatReplay,
    Scene,
}
impl StructuredKind {
    pub fn name(self) -> &'static str {
        match self {
            Self::CombatReplay => "combat_replay",
            Self::Scene => "scene",
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DocumentRevision {
    pub schema_version: u32,
    pub id: Uuid,
    pub asset_id: Uuid,
    pub parent: Option<Uuid>,
    pub sha256: String,
    pub created_at_ms: i64,
    pub content: Value,
}

impl Engine {
    pub fn create_document(
        &mut self,
        project: Uuid,
        name: &str,
        kind: StructuredKind,
        content: Value,
    ) -> Result<Asset> {
        label(name)?;
        self.project(project)?;
        let source = serde_json::to_string(&content)?;
        if source.len() > 8 * 1024 * 1024 {
            return Err(Error::Invalid("structured asset exceeds 8 MiB".into()));
        }
        // Structured assets are validated by type before entering the same revision/content store.
        match kind {
            StructuredKind::Scene => {
                let scene: crate::scene::SceneDocument =
                    serde_json::from_value(content).map_err(|e| Error::Invalid(e.to_string()))?;
                crate::scene::validate_scene(&scene)?;
            }
            StructuredKind::CombatReplay => {
                let replay: crate::combat::CombatReplay =
                    serde_json::from_value(content).map_err(|e| Error::Invalid(e.to_string()))?;
                crate::combat::validate_replay(&replay)?;
            }
        }
        let asset = Asset {
            id: Uuid::new_v4(),
            project_id: project,
            name: name.into(),
            asset_type: kind.name().into(),
            head: Uuid::new_v4(),
        };
        let hash = digest(source.as_bytes());
        let timestamp = now();
        let tx = self
            .db
            .transaction_with_behavior(rusqlite::TransactionBehavior::Immediate)?;
        tx.execute(
            "INSERT OR IGNORE INTO sources VALUES(?1,?2)",
            params![hash, source],
        )?;
        tx.execute(
            "INSERT INTO assets VALUES(?1,?2,?3,?4)",
            params![
                asset.id.to_string(),
                project.to_string(),
                name,
                asset.head.to_string()
            ],
        )?;
        tx.execute(
            "INSERT INTO revisions VALUES(?1,?2,NULL,?3,'Structured asset creation',?4)",
            params![
                asset.head.to_string(),
                asset.id.to_string(),
                hash,
                timestamp
            ],
        )?;
        tx.execute(
            "INSERT INTO asset_kinds VALUES(?1,?2)",
            params![asset.id.to_string(), kind.name()],
        )?;
        tx.commit()?;
        Ok(asset)
    }

    pub fn document(&self, asset: Uuid, revision: Option<Uuid>) -> Result<DocumentRevision> {
        if self.asset(asset)?.asset_type == "svg" {
            return Err(Error::Invalid("expected a structured asset".into()));
        }
        let raw = self.load_revision(asset, revision)?;
        Ok(DocumentRevision {
            schema_version: 1,
            id: raw.id,
            asset_id: asset,
            parent: raw.parent,
            sha256: raw.sha256,
            created_at_ms: raw.created_at_ms,
            content: serde_json::from_str(&raw.svg)?,
        })
    }

    pub fn combat_replay(
        &self,
        asset: Uuid,
        revision: Option<Uuid>,
    ) -> Result<crate::combat::CombatReplay> {
        if self.asset(asset)?.asset_type != "combat_replay" {
            return Err(Error::Invalid("expected combat_replay asset".into()));
        }
        let replay = serde_json::from_value(self.document(asset, revision)?.content)?;
        crate::combat::validate_replay(&replay)?;
        Ok(replay)
    }
}
