//! Operator-side local worker supervision. No shell or client-controlled executable.
use assetengine_core::{Engine, JobFailure, JobLease, JobState};
use std::{
    path::Path,
    process::{Child, Command, Stdio},
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
    },
    thread::{self, JoinHandle},
    time::{Duration, SystemTime, UNIX_EPOCH},
};

pub struct Runtime {
    stop: Arc<AtomicBool>,
    thread: Option<JoinHandle<()>>,
}

impl Runtime {
    pub fn start(root: &Path) -> std::io::Result<Self> {
        let root = root.to_path_buf();
        let executable = std::env::current_exe()?;
        let stop = Arc::new(AtomicBool::new(false));
        let signal = stop.clone();
        let thread = thread::Builder::new()
            .name("assetengine-worker".into())
            .spawn(move || {
                if let Err(error) = run(&root, &executable, &signal, true) {
                    eprintln!("{}", serde_json::json!({"worker_error":error.to_string()}));
                }
            })?;
        Ok(Self {
            stop,
            thread: Some(thread),
        })
    }
}

impl Drop for Runtime {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }
}

/// Drain available jobs for one-shot CLI callers; queued jobs also survive for the next MCP host.
pub fn drain(root: &Path) -> Result<(), Box<dyn std::error::Error>> {
    run(
        root,
        &std::env::current_exe()?,
        &AtomicBool::new(false),
        false,
    )
}

fn run(
    root: &Path,
    executable: &Path,
    stop: &AtomicBool,
    persistent: bool,
) -> Result<(), Box<dyn std::error::Error>> {
    let mut engine = Engine::open(root)?;
    while !stop.load(Ordering::Acquire) {
        match engine.claim_job()? {
            Some(lease) => supervise(&mut engine, executable, lease, stop)?,
            None if !persistent => break,
            None => thread::sleep(Duration::from_millis(50)),
        }
    }
    Ok(())
}

struct Worker(Child);
impl Drop for Worker {
    fn drop(&mut self) {
        // Kill/reap on every error and shutdown path, including supervisor panics.
        let _ = self.0.kill();
        let _ = self.0.wait();
    }
}

fn supervise(
    engine: &mut Engine,
    executable: &Path,
    lease: JobLease,
    stop: &AtomicBool,
) -> Result<(), Box<dyn std::error::Error>> {
    let id = lease.job.id;
    let token = lease.token;
    let mut command = Command::new(executable);
    command
        .arg("--root")
        .arg(engine.root())
        .arg("internal-job-worker")
        .arg(id.to_string())
        .arg(token.to_string())
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x08000000); // CREATE_NO_WINDOW
    }
    let child = match command.spawn() {
        Ok(child) => Worker(child),
        Err(error) => {
            engine.finish_job(
                id,
                token,
                Err(JobFailure {
                    code: "WORKER_SPAWN_FAILED".into(),
                    message: error.to_string(),
                }),
            )?;
            return Ok(());
        }
    };
    monitor(engine, lease, child, stop)
}

fn monitor(
    engine: &mut Engine,
    lease: JobLease,
    mut child: Worker,
    stop: &AtomicBool,
) -> Result<(), Box<dyn std::error::Error>> {
    let id = lease.job.id;
    let token = lease.token;
    loop {
        let job = engine.job(id)?;
        let timestamp = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap_or_default()
            .as_millis();
        let timed_out = job.deadline_ms.is_some_and(|d| timestamp >= d as u128);
        if job.state != JobState::Running || timed_out || stop.load(Ordering::Acquire) {
            drop(child); // Stop work before releasing the claim or returning.
            engine.finish_job(
                id,
                token,
                Err(JobFailure {
                    code: "WORKER_SHUTDOWN".into(),
                    message: "Worker supervisor stopped".into(),
                }),
            )?;
            return Ok(());
        }
        if let Some(status) = child.0.try_wait()? {
            engine.finish_job(
                id,
                token,
                Err(JobFailure {
                    code: "WORKER_EXITED".into(),
                    message: format!("Worker exited without publishing a result ({status})"),
                }),
            )?;
            return Ok(());
        }
        thread::sleep(Duration::from_millis(20));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use assetengine_core::{JobKind, JobState};

    #[test]
    fn waiting_child() {
        if std::env::var_os("ASSETENGINE_TEST_CHILD").is_some() {
            loop {
                thread::park();
            }
        }
    }

    fn child() -> Worker {
        Worker(
            Command::new(std::env::current_exe().unwrap())
                .args(["--exact", "runtime::tests::waiting_child"])
                .env("ASSETENGINE_TEST_CHILD", "1")
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .spawn()
                .unwrap(),
        )
    }

    #[test]
    fn supervisor_reaps_cancelled_child_and_shutdown_child() {
        let dir = tempfile::tempdir().unwrap();
        let mut engine = Engine::open(dir.path()).unwrap();
        let project = engine.create_project("Supervision").unwrap();
        let asset = engine
            .create_asset(
                project.id,
                "A",
                include_str!("../../assetengine_core/examples/inventory-icon.svg"),
            )
            .unwrap();
        let job = engine
            .submit_job(asset.id, None, JobKind::Render, 30_000)
            .unwrap();
        let lease = engine.claim_job().unwrap().unwrap();
        engine.cancel_job(job.id).unwrap();
        monitor(&mut engine, lease, child(), &AtomicBool::new(false)).unwrap();
        assert_eq!(engine.job(job.id).unwrap().state, JobState::Cancelled);
        let job = engine
            .submit_job(asset.id, None, JobKind::Render, 30_000)
            .unwrap();
        let lease = engine.claim_job().unwrap().unwrap();
        monitor(&mut engine, lease, child(), &AtomicBool::new(true)).unwrap();
        let job = engine.job(job.id).unwrap();
        assert_eq!(job.state, JobState::Failed);
        assert_eq!(job.error.unwrap().code, "WORKER_SHUTDOWN");

        let job = engine
            .submit_job(asset.id, None, JobKind::Render, 1)
            .unwrap();
        let lease = engine.claim_job().unwrap().unwrap();
        thread::sleep(Duration::from_millis(10));
        monitor(&mut engine, lease, child(), &AtomicBool::new(false)).unwrap();
        let job = engine.job(job.id).unwrap();
        assert_eq!(job.state, JobState::TimedOut);
        assert_eq!(job.error.unwrap().code, "TIMEOUT");
    }

    #[test]
    fn supervisor_records_spawn_failure() {
        let dir = tempfile::tempdir().unwrap();
        let mut engine = Engine::open(dir.path()).unwrap();
        let project = engine.create_project("Supervision").unwrap();
        let asset = engine
            .create_asset(
                project.id,
                "A",
                include_str!("../../assetengine_core/examples/inventory-icon.svg"),
            )
            .unwrap();
        let job = engine
            .submit_job(asset.id, None, JobKind::Render, 30_000)
            .unwrap();
        let lease = engine.claim_job().unwrap().unwrap();
        supervise(
            &mut engine,
            &dir.path().join("missing-worker.exe"),
            lease,
            &AtomicBool::new(false),
        )
        .unwrap();
        let job = engine.job(job.id).unwrap();
        assert_eq!(job.state, JobState::Failed);
        assert_eq!(job.error.unwrap().code, "WORKER_SPAWN_FAILED");
    }
}
