use crate::{Artifact, Asset, Error, Project, Result, Revision, digest, label, now, svg};
use rusqlite::{Connection, OptionalExtension, params};
use std::{
    fs::{self, OpenOptions},
    io::Write,
    path::{Path, PathBuf},
    time::Duration,
};
use uuid::Uuid;

pub struct Engine {
    pub(crate) db: Connection,
    pub(crate) root: PathBuf,
}

impl Engine {
    pub fn open(root: impl AsRef<Path>) -> Result<Self> {
        fs::create_dir_all(root.as_ref())?;
        let root = fs::canonicalize(root)?;
        fs::create_dir_all(root.join("artifacts"))?;
        let mut db = Connection::open(root.join("assetengine.sqlite3"))?;
        db.busy_timeout(Duration::from_secs(5))?;
        db.execute_batch("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL;")?;
        let tx = db.transaction_with_behavior(rusqlite::TransactionBehavior::Immediate)?;
        let version: u32 = tx.query_row("PRAGMA user_version", [], |r| r.get(0))?;
        if version > 4 {
            return Err(Error::Invalid(format!(
                "unsupported database schema {version}"
            )));
        }
        tx.execute_batch("
            CREATE TABLE IF NOT EXISTS projects(id TEXT PRIMARY KEY, name TEXT NOT NULL, created INTEGER NOT NULL);
            CREATE TABLE IF NOT EXISTS sources(hash TEXT PRIMARY KEY, svg TEXT NOT NULL);
            CREATE TABLE IF NOT EXISTS assets(id TEXT PRIMARY KEY, project TEXT NOT NULL REFERENCES projects(id), name TEXT NOT NULL, head TEXT NOT NULL);
            CREATE TABLE IF NOT EXISTS revisions(id TEXT PRIMARY KEY, asset TEXT NOT NULL REFERENCES assets(id), parent TEXT REFERENCES revisions(id), hash TEXT NOT NULL REFERENCES sources(hash), message TEXT NOT NULL, created INTEGER NOT NULL);
            CREATE INDEX IF NOT EXISTS revisions_asset ON revisions(asset);
            CREATE TABLE IF NOT EXISTS jobs(id TEXT PRIMARY KEY, state TEXT NOT NULL, created INTEGER NOT NULL, data TEXT NOT NULL);
            CREATE INDEX IF NOT EXISTS jobs_queue ON jobs(state,created,id);
            CREATE TABLE IF NOT EXISTS asset_kinds(asset TEXT PRIMARY KEY REFERENCES assets(id),kind TEXT NOT NULL);
            CREATE TABLE IF NOT EXISTS design_directions(project TEXT PRIMARY KEY REFERENCES projects(id),id TEXT NOT NULL,data TEXT NOT NULL);
            CREATE TABLE IF NOT EXISTS design_reviews(asset TEXT NOT NULL REFERENCES assets(id),revision TEXT NOT NULL REFERENCES revisions(id),direction TEXT NOT NULL,data TEXT NOT NULL,PRIMARY KEY(asset,revision,direction));
            CREATE TABLE IF NOT EXISTS design_evidence(path TEXT PRIMARY KEY,revision TEXT NOT NULL,hash TEXT NOT NULL,media TEXT NOT NULL);
            PRAGMA user_version=4;")?;
        tx.commit()?;
        Ok(Self { db, root })
    }

    pub fn root(&self) -> &Path {
        &self.root
    }

    pub fn create_project(&self, name: &str) -> Result<Project> {
        label(name)?;
        let project = Project {
            id: Uuid::new_v4(),
            name: name.into(),
            created_at_ms: now(),
        };
        self.db.execute(
            "INSERT INTO projects VALUES(?1,?2,?3)",
            params![project.id.to_string(), name, project.created_at_ms],
        )?;
        Ok(project)
    }

    pub fn project(&self, id: Uuid) -> Result<Project> {
        self.db
            .query_row(
                "SELECT name,created FROM projects WHERE id=?1",
                [id.to_string()],
                |r| {
                    Ok(Project {
                        id,
                        name: r.get(0)?,
                        created_at_ms: r.get(1)?,
                    })
                },
            )
            .optional()?
            .ok_or_else(|| Error::NotFound(format!("project {id}")))
    }

    pub fn create_asset(&mut self, project: Uuid, name: &str, source: &str) -> Result<Asset> {
        label(name)?;
        svg::parse(source)?;
        self.project(project)?;
        let asset = Asset {
            id: Uuid::new_v4(),
            project_id: project,
            name: name.into(),
            asset_type: "svg".into(),
            head: Uuid::new_v4(),
        };
        let hash = digest(source.as_bytes());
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
            "INSERT INTO revisions VALUES(?1,?2,NULL,?3,'Initial creation',?4)",
            params![asset.head.to_string(), asset.id.to_string(), hash, now()],
        )?;
        tx.commit()?;
        Ok(asset)
    }

    pub fn asset(&self, id: Uuid) -> Result<Asset> {
        let row: Option<(String, String, String, String)> = self
            .db
            .query_row(
                "SELECT a.project,a.name,a.head,coalesce(k.kind,'svg') FROM assets a LEFT JOIN asset_kinds k ON a.id=k.asset WHERE a.id=?1",
                [id.to_string()],
                |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?,r.get(3)?)),
            )
            .optional()?;
        let (project, name, head, kind) =
            row.ok_or_else(|| Error::NotFound(format!("asset {id}")))?;
        Ok(Asset {
            id,
            project_id: parse_id(&project)?,
            name,
            asset_type: kind,
            head: parse_id(&head)?,
        })
    }

    pub fn revision(&self, asset: Uuid, revision: Option<Uuid>) -> Result<Revision> {
        if self.asset(asset)?.asset_type != "svg" {
            return Err(Error::Invalid("operation requires an SVG asset".into()));
        }
        self.load_revision(asset, revision)
    }

    pub(crate) fn load_revision(&self, asset: Uuid, revision: Option<Uuid>) -> Result<Revision> {
        let id = revision.unwrap_or(self.asset(asset)?.head);
        let row: Option<(Option<String>, String, String, i64, String)> = self.db.query_row(
            "SELECT r.parent,r.hash,r.message,r.created,s.svg FROM revisions r JOIN sources s ON r.hash=s.hash WHERE r.id=?1 AND r.asset=?2",
            params![id.to_string(), asset.to_string()], |r| Ok((r.get(0)?,r.get(1)?,r.get(2)?,r.get(3)?,r.get(4)?))).optional()?;
        let (parent, sha256, message, created_at_ms, svg) =
            row.ok_or_else(|| Error::NotFound(format!("revision {id} for asset {asset}")))?;
        if digest(svg.as_bytes()) != sha256 {
            return Err(Error::Invalid("source integrity mismatch".into()));
        }
        Ok(Revision {
            schema_version: 1,
            id,
            asset_id: asset,
            parent: parent.as_deref().map(parse_id).transpose()?,
            sha256,
            message,
            created_at_ms,
            svg,
        })
    }

    pub fn modify(
        &mut self,
        asset: Uuid,
        expected: Uuid,
        source: &str,
        message: &str,
    ) -> Result<Revision> {
        if self.asset(asset)?.asset_type != "svg" {
            return Err(Error::Invalid(
                "SVG modification cannot change a structured asset".into(),
            ));
        }
        label(message)?;
        svg::parse(source)?;
        let id = Uuid::new_v4();
        let hash = digest(source.as_bytes());
        let tx = self
            .db
            .transaction_with_behavior(rusqlite::TransactionBehavior::Immediate)?;
        let head: Option<String> = tx
            .query_row(
                "SELECT head FROM assets WHERE id=?1",
                [asset.to_string()],
                |r| r.get(0),
            )
            .optional()?;
        let current = parse_id(&head.ok_or_else(|| Error::NotFound(format!("asset {asset}")))?)?;
        if current != expected {
            return Err(Error::Conflict { expected, current });
        }
        tx.execute(
            "INSERT OR IGNORE INTO sources VALUES(?1,?2)",
            params![hash, source],
        )?;
        tx.execute(
            "INSERT INTO revisions VALUES(?1,?2,?3,?4,?5,?6)",
            params![
                id.to_string(),
                asset.to_string(),
                expected.to_string(),
                hash,
                message,
                now()
            ],
        )?;
        tx.execute(
            "UPDATE assets SET head=?1 WHERE id=?2",
            params![id.to_string(), asset.to_string()],
        )?;
        tx.commit()?;
        self.revision(asset, Some(id))
    }

    pub fn history(&self, asset: Uuid) -> Result<Vec<Revision>> {
        let mut next = Some(self.asset(asset)?.head);
        let mut result = Vec::new();
        while let Some(id) = next {
            let revision = self.revision(asset, Some(id))?;
            next = revision.parent;
            result.push(revision);
        }
        Ok(result)
    }

    pub fn rollback(&mut self, asset: Uuid, expected: Uuid, target: Uuid) -> Result<Revision> {
        let revision = self.revision(asset, Some(target))?;
        self.modify(
            asset,
            expected,
            &revision.svg,
            &format!("Rollback to {target}"),
        )
    }

    pub fn inspect(&self, asset: Uuid, revision: Option<Uuid>) -> Result<serde_json::Value> {
        let rev = self.revision(asset, revision)?;
        let (_, info) = svg::parse(&rev.svg)?;
        Ok(serde_json::json!({"asset":self.asset(asset)?, "revision":rev, "info":info}))
    }

    pub fn validate(&self, asset: Uuid, revision: Option<Uuid>) -> Result<svg::Validation> {
        Ok(svg::validate(&self.revision(asset, revision)?.svg))
    }

    pub fn render(&self, asset: Uuid, revision: Option<Uuid>) -> Result<Artifact> {
        let rev = self.revision(asset, revision)?;
        self.write_artifact(rev.id, "png", "image/png", &svg::render(&rev.svg)?)
    }

    pub fn export(&self, asset: Uuid, revision: Option<Uuid>) -> Result<Vec<Artifact>> {
        let revision = self.load_revision(asset, revision)?.id;
        self.require_design_review(asset, Some(revision))?;
        let mut artifacts = self.export_draft(asset, Some(revision))?;
        for a in &mut artifacts {
            a.quality_state = "REVIEWED".into();
        }
        Ok(artifacts)
    }

    /// Unapproved intermediate files for inspection; never a final deliverable.
    pub fn export_draft(&self, asset: Uuid, revision: Option<Uuid>) -> Result<Vec<Artifact>> {
        let rev = self.revision(asset, revision)?;
        let png = svg::render(&rev.svg)?;
        Ok(vec![
            self.write_artifact(rev.id, "svg", "image/svg+xml", rev.svg.as_bytes())?,
            self.write_artifact(rev.id, "png", "image/png", &png)?,
        ])
    }

    pub fn compare(&self, asset: Uuid, left: Uuid, right: Uuid) -> Result<serde_json::Value> {
        let a = self.revision(asset, Some(left))?;
        let b = self.revision(asset, Some(right))?;
        Ok(
            serde_json::json!({"left":left,"right":right,"source_changed":a.sha256 != b.sha256,
            "left_info":svg::parse(&a.svg)?.1,"right_info":svg::parse(&b.svg)?.1,
            "visual_quality":"NOT_EVALUATED"}),
        )
    }

    pub(crate) fn write_artifact(
        &self,
        revision: Uuid,
        extension: &str,
        media: &str,
        bytes: &[u8],
    ) -> Result<Artifact> {
        let path = self.root.join("artifacts").join(format!(
            "{revision}-{}.{}",
            Uuid::new_v4(),
            extension
        ));
        let mut file = OpenOptions::new()
            .write(true)
            .create_new(true)
            .open(&path)?;
        file.write_all(bytes)?;
        file.sync_all()?;
        let artifact = Artifact {
            quality_state: "DRAFT_NOT_APPROVED".into(),
            revision_id: revision,
            path: path.to_string_lossy().into(),
            media_type: media.into(),
            sha256: digest(bytes),
            bytes: bytes.len(),
        };
        self.db.execute(
            "INSERT INTO design_evidence VALUES(?1,?2,?3,?4)",
            params![artifact.path, revision.to_string(), artifact.sha256, media],
        )?;
        Ok(artifact)
    }
}

fn parse_id(value: &str) -> Result<Uuid> {
    Uuid::parse_str(value).map_err(|_| Error::Invalid("invalid stored UUID".into()))
}
