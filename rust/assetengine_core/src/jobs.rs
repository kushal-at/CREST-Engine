//! Durable local jobs. All transitions serialize through SQLite transactions.
use crate::{Artifact, Engine, Error, Result, now};
use rusqlite::{Connection, OptionalExtension, TransactionBehavior, params};
use serde::{Deserialize, Serialize};
use uuid::Uuid;

const QUEUE_LIMIT: i64 = 128;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum JobKind {
    Render,
    Export,
    CombatExport,
    SceneExport,
    DraftExport,
    CombatPreview,
    ScenePreview,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum JobState {
    Queued,
    Running,
    CancelRequested,
    Succeeded,
    Failed,
    Cancelled,
    TimedOut,
}

impl JobState {
    pub fn terminal(self) -> bool {
        !matches!(self, Self::Queued | Self::Running | Self::CancelRequested)
    }
    fn name(self) -> &'static str {
        match self {
            Self::Queued => "queued",
            Self::Running => "running",
            Self::CancelRequested => "cancel_requested",
            Self::Succeeded => "succeeded",
            Self::Failed => "failed",
            Self::Cancelled => "cancelled",
            Self::TimedOut => "timed_out",
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct JobFailure {
    pub code: String,
    pub message: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Job {
    pub schema_version: u32,
    pub id: Uuid,
    pub asset_id: Uuid,
    /// Resolved at submission, so later edits cannot change the queued work.
    pub revision_id: Uuid,
    pub kind: JobKind,
    pub state: JobState,
    pub created_at_ms: i64,
    pub updated_at_ms: i64,
    pub timeout_ms: u32,
    pub deadline_ms: Option<i64>,
    /// Stage evidence only: queued=0, claimed=10, published=100. No invented intermediate estimates.
    pub progress: u8,
    pub artifacts: Vec<Artifact>,
    pub error: Option<JobFailure>,
    /// A fencing token, stored but excluded from public job responses.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    lease: Option<Uuid>,
}

/// Issued only to the operator-side worker runtime, never by an MCP tool.
pub struct JobLease {
    pub job: Job,
    pub token: Uuid,
}

impl Engine {
    pub fn submit_job(
        &mut self,
        asset: Uuid,
        revision: Option<Uuid>,
        kind: JobKind,
        timeout_ms: u32,
    ) -> Result<Job> {
        if !(1..=60_000).contains(&timeout_ms) {
            return Err(Error::Invalid("timeout_ms must be 1..60000".into()));
        }
        let asset_kind = self.asset(asset)?.asset_type;
        let expected = match kind {
            JobKind::CombatExport | JobKind::CombatPreview => "combat_replay",
            JobKind::SceneExport | JobKind::ScenePreview => "scene",
            _ => "svg",
        };
        if asset_kind != expected {
            return Err(Error::Invalid(format!(
                "job kind requires {expected} asset"
            )));
        }
        let revision = self.load_revision(asset, revision)?;
        if matches!(
            kind,
            JobKind::Export | JobKind::CombatExport | JobKind::SceneExport
        ) {
            self.require_design_review(asset, Some(revision.id))?;
        }
        let timestamp = now();
        let job = Job {
            schema_version: 1,
            id: Uuid::new_v4(),
            asset_id: asset,
            revision_id: revision.id,
            kind,
            state: JobState::Queued,
            created_at_ms: timestamp,
            updated_at_ms: timestamp,
            timeout_ms,
            deadline_ms: None,
            progress: 0,
            artifacts: vec![],
            error: None,
            lease: None,
        };
        let tx = self
            .db
            .transaction_with_behavior(TransactionBehavior::Immediate)?;
        let queued: i64 =
            tx.query_row("SELECT count(*) FROM jobs WHERE state='queued'", [], |r| {
                r.get(0)
            })?;
        if queued >= QUEUE_LIMIT {
            return Err(Error::Invalid("job queue is full (128 queued jobs)".into()));
        }
        tx.execute(
            "INSERT INTO jobs VALUES(?1,'queued',?2,?3)",
            params![job.id.to_string(), timestamp, serde_json::to_string(&job)?],
        )?;
        tx.commit()?;
        Ok(job)
    }

    pub fn job(&self, id: Uuid) -> Result<Job> {
        let mut job = load(&self.db, id)?;
        job.lease = None;
        Ok(job)
    }

    /// Returns at most the 100 most recent jobs. State filtering is applied by SQLite.
    pub fn jobs(&self, state: Option<JobState>) -> Result<Vec<Job>> {
        let mut statement = self.db.prepare("SELECT data FROM jobs WHERE (?1 IS NULL OR state=?1) ORDER BY created DESC,id DESC LIMIT 100")?;
        let rows = statement.query_map([state.map(JobState::name)], |r| r.get::<_, String>(0))?;
        rows.map(|row| {
            let mut job: Job = serde_json::from_str(&row?)?;
            job.lease = None;
            Ok(job)
        })
        .collect()
    }

    pub fn cancel_job(&mut self, id: Uuid) -> Result<Job> {
        let tx = self
            .db
            .transaction_with_behavior(TransactionBehavior::Immediate)?;
        let mut job = load(&tx, id)?;
        if matches!(job.state, JobState::Queued | JobState::Running) {
            job.state = if job.state == JobState::Queued {
                JobState::Cancelled
            } else {
                JobState::CancelRequested
            };
            job.updated_at_ms = now();
            job.error = Some(JobFailure {
                code: "CANCELLED".into(),
                message: "Cancelled by client".into(),
            });
            if job.state == JobState::Cancelled {
                job.lease = None;
            }
            save(&tx, &job)?;
        }
        tx.commit()?;
        job.lease = None;
        Ok(job)
    }

    /// Atomic claim, globally limited to one running job per root across runtimes.
    /// Expired claims become timed_out instead of being silently re-executed.
    pub fn claim_job(&mut self) -> Result<Option<JobLease>> {
        let tx = self
            .db
            .transaction_with_behavior(TransactionBehavior::Immediate)?;
        let mut active =
            tx.prepare("SELECT data FROM jobs WHERE state IN ('running','cancel_requested')")?;
        let rows = active
            .query_map([], |r| r.get::<_, String>(0))?
            .collect::<std::result::Result<Vec<_>, _>>()?;
        drop(active);
        let mut occupied = false;
        for row in rows {
            let mut job: Job = serde_json::from_str(&row)?;
            if expired(&job) {
                if job.state == JobState::CancelRequested {
                    acknowledge_cancel(&mut job);
                } else {
                    timeout(&mut job);
                }
                save(&tx, &job)?;
            } else {
                occupied = true;
            }
        }
        if occupied {
            tx.commit()?;
            return Ok(None);
        }
        let id: Option<String> = tx
            .query_row(
                "SELECT id FROM jobs WHERE state='queued' ORDER BY created,id LIMIT 1",
                [],
                |r| r.get(0),
            )
            .optional()?;
        let Some(id) = id else {
            tx.commit()?;
            return Ok(None);
        };
        let id =
            Uuid::parse_str(&id).map_err(|_| Error::Invalid("invalid stored job ID".into()))?;
        let mut job = load(&tx, id)?;
        let token = Uuid::new_v4();
        job.state = JobState::Running;
        job.updated_at_ms = now();
        job.deadline_ms = Some(job.updated_at_ms + i64::from(job.timeout_ms));
        job.progress = 10;
        job.lease = Some(token);
        save(&tx, &job)?;
        tx.commit()?;
        job.lease = None;
        Ok(Some(JobLease { job, token }))
    }

    /// Worker entry point. Completion is fenced against cancellation, expiry and stale claims.
    pub fn execute_job(&mut self, id: Uuid, token: Uuid) -> Result<Job> {
        let job = load(&self.db, id)?;
        if job.state != JobState::Running || job.lease != Some(token) {
            return Err(Error::Invalid("job lease is not active".into()));
        }
        if expired(&job) {
            return self.finish_job(
                id,
                token,
                Err(JobFailure {
                    code: "TIMEOUT".into(),
                    message: "Execution deadline expired".into(),
                }),
            );
        }
        let result = match job.kind {
            JobKind::DraftExport => self.export_draft(job.asset_id, Some(job.revision_id)),
            JobKind::CombatPreview => {
                crate::combat::export_combat_preview(self, job.asset_id, Some(job.revision_id))
            }
            JobKind::ScenePreview => {
                crate::scene::export_scene_preview(self, job.asset_id, Some(job.revision_id))
            }
            JobKind::Render => self
                .render(job.asset_id, Some(job.revision_id))
                .map(|a| vec![a]),
            JobKind::Export => self.export(job.asset_id, Some(job.revision_id)),
            JobKind::CombatExport => {
                crate::combat::export_combat_bundle(self, job.asset_id, Some(job.revision_id))
            }
            JobKind::SceneExport => {
                crate::scene::export_scene(self, job.asset_id, Some(job.revision_id))
            }
        }
        .map_err(|e| JobFailure {
            code: e.code().into(),
            message: e.to_string(),
        });
        self.finish_job(id, token, result)
    }

    /// The supervisor uses this after process failure or shutdown as well as success.
    pub fn finish_job(
        &mut self,
        id: Uuid,
        token: Uuid,
        result: std::result::Result<Vec<Artifact>, JobFailure>,
    ) -> Result<Job> {
        let tx = self
            .db
            .transaction_with_behavior(TransactionBehavior::Immediate)?;
        let mut job = load(&tx, id)?;
        if job.state == JobState::CancelRequested && job.lease == Some(token) {
            acknowledge_cancel(&mut job);
            save(&tx, &job)?;
        } else if job.state == JobState::Running && job.lease == Some(token) {
            if expired(&job) {
                timeout(&mut job);
            } else {
                job.updated_at_ms = now();
                match result {
                    Ok(artifacts) => {
                        job.state = JobState::Succeeded;
                        job.progress = 100;
                        job.artifacts = artifacts;
                    }
                    Err(error) => {
                        job.state = JobState::Failed;
                        job.error = Some(error);
                    }
                }
                job.lease = None;
            }
            save(&tx, &job)?;
        }
        tx.commit()?;
        job.lease = None;
        Ok(job)
    }
}

fn load(db: &Connection, id: Uuid) -> Result<Job> {
    let data: Option<String> = db
        .query_row("SELECT data FROM jobs WHERE id=?1", [id.to_string()], |r| {
            r.get(0)
        })
        .optional()?;
    let data = data.ok_or_else(|| Error::NotFound(format!("job {id}")))?;
    Ok(serde_json::from_str(&data)?)
}

fn save(db: &Connection, job: &Job) -> Result<()> {
    db.execute(
        "UPDATE jobs SET state=?1,data=?2 WHERE id=?3",
        params![
            job.state.name(),
            serde_json::to_string(job)?,
            job.id.to_string()
        ],
    )?;
    Ok(())
}

fn expired(job: &Job) -> bool {
    job.deadline_ms.is_some_and(|deadline| now() >= deadline)
}

fn timeout(job: &mut Job) {
    job.state = JobState::TimedOut;
    job.updated_at_ms = now();
    job.error = Some(JobFailure {
        code: "TIMEOUT".into(),
        message: "Execution deadline expired".into(),
    });
    job.lease = None;
}

fn acknowledge_cancel(job: &mut Job) {
    job.state = JobState::Cancelled;
    job.updated_at_ms = now();
    job.lease = None;
}
