use assetengine_core::{Engine, JobKind, JobState};
use uuid::Uuid;

const SVG: &str = include_str!("../examples/inventory-icon.svg");

fn fixture() -> (tempfile::TempDir, Engine, assetengine_core::Asset) {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Jobs").unwrap();
    let asset = engine.create_asset(project.id, "Crystal", SVG).unwrap();
    (dir, engine, asset)
}

#[test]
fn pinned_jobs_survive_reopen_and_publish_real_artifacts() {
    let (dir, mut engine, asset) = fixture();
    let queued = engine
        .submit_job(asset.id, None, JobKind::DraftExport, 30_000)
        .unwrap();
    engine
        .modify(
            asset.id,
            asset.head,
            &SVG.replace("#62e8ff", "#a2ffcb"),
            "Later edit",
        )
        .unwrap();
    drop(engine);
    let mut engine = Engine::open(dir.path()).unwrap();
    let lease = engine.claim_job().unwrap().unwrap();
    assert_eq!(lease.job.id, queued.id);
    assert_eq!(lease.job.revision_id, asset.head);
    assert_eq!(lease.job.progress, 10);
    assert!(
        serde_json::to_value(engine.job(queued.id).unwrap())
            .unwrap()
            .get("lease")
            .is_none()
    );
    let result = engine.execute_job(queued.id, lease.token).unwrap();
    assert_eq!(result.state, JobState::Succeeded);
    assert_eq!(result.progress, 100);
    assert_eq!(result.artifacts.len(), 2);
    assert_eq!(
        std::fs::read_to_string(&result.artifacts[0].path).unwrap(),
        SVG
    );
    assert!(result.artifacts.iter().all(|a| a.revision_id == asset.head));
    assert_eq!(
        engine.cancel_job(queued.id).unwrap().state,
        JobState::Succeeded
    );
    assert!(engine.execute_job(queued.id, lease.token).is_err());
}

#[test]
fn cancellation_fences_workers_and_is_idempotent() {
    let (dir, mut engine, asset) = fixture();
    let job = engine
        .submit_job(asset.id, None, JobKind::Render, 30_000)
        .unwrap();
    let mut other = Engine::open(dir.path()).unwrap();
    let cancelled = other.cancel_job(job.id).unwrap();
    assert_eq!(cancelled.state, JobState::Cancelled);
    assert!(engine.claim_job().unwrap().is_none());
    assert_eq!(
        other.cancel_job(job.id).unwrap().updated_at_ms,
        cancelled.updated_at_ms
    );
    let job = engine
        .submit_job(asset.id, None, JobKind::Render, 30_000)
        .unwrap();
    let lease = engine.claim_job().unwrap().unwrap();
    assert!(other.claim_job().unwrap().is_none());
    assert_eq!(
        other.cancel_job(job.id).unwrap().state,
        JobState::CancelRequested
    );
    assert!(other.claim_job().unwrap().is_none());
    assert!(engine.execute_job(job.id, lease.token).is_err());
    assert_eq!(
        engine
            .finish_job(job.id, lease.token, Ok(vec![]))
            .unwrap()
            .state,
        JobState::Cancelled
    );
    assert!(engine.job(job.id).unwrap().artifacts.is_empty());
    assert_eq!(engine.jobs(Some(JobState::Cancelled)).unwrap().len(), 2);
}

#[test]
fn expired_claim_is_recovered_and_stale_completion_is_rejected() {
    let (dir, mut engine, asset) = fixture();
    let job = engine
        .submit_job(asset.id, None, JobKind::Render, 30_000)
        .unwrap();
    let lease = engine.claim_job().unwrap().unwrap();
    // Advance the stored deadline, without sleep or a timing-dependent test.
    let db = rusqlite::Connection::open(dir.path().join("assetengine.sqlite3")).unwrap();
    let data: String = db
        .query_row(
            "SELECT data FROM jobs WHERE id=?1",
            [job.id.to_string()],
            |r| r.get(0),
        )
        .unwrap();
    let mut data: serde_json::Value = serde_json::from_str(&data).unwrap();
    data["deadline_ms"] = 0.into();
    db.execute(
        "UPDATE jobs SET data=?1 WHERE id=?2",
        rusqlite::params![data.to_string(), job.id.to_string()],
    )
    .unwrap();
    drop(db);
    drop(engine);
    let mut recovered = Engine::open(dir.path()).unwrap();
    assert!(recovered.claim_job().unwrap().is_none());
    let timed_out = recovered.job(job.id).unwrap();
    assert_eq!(timed_out.state, JobState::TimedOut);
    assert_eq!(timed_out.error.unwrap().code, "TIMEOUT");
    assert_eq!(
        recovered
            .finish_job(job.id, lease.token, Ok(vec![]))
            .unwrap()
            .state,
        JobState::TimedOut
    );
}

#[test]
fn failed_claims_and_invalid_arguments_preserve_queue_invariants() {
    let (_dir, mut engine, asset) = fixture();
    assert!(
        engine
            .submit_job(asset.id, None, JobKind::Render, 0)
            .is_err()
    );
    assert!(
        engine
            .submit_job(asset.id, None, JobKind::Render, 60_001)
            .is_err()
    );
    assert!(
        engine
            .submit_job(asset.id, Some(Uuid::new_v4()), JobKind::Render, 30_000)
            .is_err()
    );
    assert!(engine.job(Uuid::new_v4()).is_err());
    let job = engine
        .submit_job(asset.id, None, JobKind::Render, 30_000)
        .unwrap();
    let lease = engine.claim_job().unwrap().unwrap();
    assert!(engine.execute_job(job.id, Uuid::new_v4()).is_err());
    let failure = assetengine_core::JobFailure {
        code: "WORKER_EXITED".into(),
        message: "Worker crashed".into(),
    };
    assert_eq!(
        engine
            .finish_job(job.id, lease.token, Err(failure))
            .unwrap()
            .state,
        JobState::Failed
    );
    for _ in 0..128 {
        engine
            .submit_job(asset.id, None, JobKind::Render, 30_000)
            .unwrap();
    }
    assert!(
        engine
            .submit_job(asset.id, None, JobKind::Render, 30_000)
            .is_err()
    );
    assert_eq!(engine.jobs(None).unwrap().len(), 100);
}

#[test]
fn version_one_database_migrates_without_losing_assets() {
    let (dir, engine, asset) = fixture();
    drop(engine);
    let db = rusqlite::Connection::open(dir.path().join("assetengine.sqlite3")).unwrap();
    db.execute_batch("DROP TABLE jobs; PRAGMA user_version=1;")
        .unwrap();
    drop(db);
    let mut upgraded = Engine::open(dir.path()).unwrap();
    assert_eq!(upgraded.revision(asset.id, None).unwrap().svg, SVG);
    assert_eq!(
        upgraded
            .submit_job(asset.id, None, JobKind::Render, 30_000)
            .unwrap()
            .state,
        JobState::Queued
    );
}
