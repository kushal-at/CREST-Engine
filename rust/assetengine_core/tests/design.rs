use assetengine_core::{Engine, JobKind, JobState, design::*};
use uuid::Uuid;
const SVG: &str = include_str!("../examples/inventory-icon.svg");
fn brief() -> DesignBrief {
    serde_json::from_str(include_str!("../examples/design-brief.json")).unwrap()
}
fn review(direction_id: Uuid, preview: assetengine_core::Artifact) -> ReviewInput {
    ReviewInput{direction_id,preview,reviewer:"Synthetic contract-test reviewer (not a production art approval)".into(),inspection:"Synthetic test evidence: exercises the review ledger and does not represent a human visual-quality judgment.".into(),findings:GATES.iter().map(|gate|GateFinding{gate:(*gate).into(),verdict:Verdict::Pass,evidence:format!("Synthetic fixture for {gate}; only used to test policy transitions.")}).collect(),corrections:vec![],unresolved:vec![]}
}
#[test]
fn strict_export_review_and_persistent_direction() {
    let dir = tempfile::tempdir().unwrap();
    let mut e = Engine::open(dir.path()).unwrap();
    let p = e.create_project("Policy test").unwrap();
    let a = e.create_asset(p.id, "Draft", SVG).unwrap();
    assert!(e.export(a.id, None).is_err());
    assert!(e.submit_job(a.id, None, JobKind::Export, 60000).is_err());
    let d = e.commit_direction(p.id, brief()).unwrap();
    assert!(e.export(a.id, None).is_err());
    let preview = e.render(a.id, None).unwrap();
    let r = e
        .record_design_review(a.id, None, review(d.id, preview))
        .unwrap();
    assert!(r.eligible);
    assert!(
        e.export(a.id, None)
            .unwrap()
            .iter()
            .all(|a| a.quality_state == "REVIEWED")
    );
    drop(e);
    let mut e = Engine::open(dir.path()).unwrap();
    assert_eq!(e.design_direction(p.id).unwrap().id, d.id);
    assert!(e.export(a.id, None).is_ok());
    let job = e.submit_job(a.id, None, JobKind::Export, 60000).unwrap();
    e.commit_direction(p.id, brief()).unwrap();
    let lease = e.claim_job().unwrap().unwrap();
    let done = e.execute_job(job.id, lease.token).unwrap();
    assert_eq!(done.state, JobState::Failed);
    assert_eq!(done.error.unwrap().code, "DESIGN_POLICY_REQUIRED");
}
#[test]
fn bad_briefs_are_rejected_and_no_style_is_blacklisted() {
    let dir = tempfile::tempdir().unwrap();
    let mut e = Engine::open(dir.path()).unwrap();
    let p = e.create_project("Directions").unwrap();
    let mut b = brief();
    b.default_critique.pop();
    assert!(e.commit_direction(p.id, b).is_err());
    let mut b = brief();
    b.selected_direction = "missing".into();
    assert!(e.commit_direction(p.id, b).is_err());
    let mut b = brief();
    b.directions[1].concept = b.directions[0].concept.clone();
    assert!(e.commit_direction(p.id, b).is_err());
    let mut b = brief();
    b.directions[0].concept="Dark neon cockpit justified by actual simulator instrument feedback and night-vision usage.".into();
    assert!(e.commit_direction(p.id, b).is_ok());
}
#[test]
fn reviews_require_real_revision_evidence_and_all_gates() {
    let dir = tempfile::tempdir().unwrap();
    let mut e = Engine::open(dir.path()).unwrap();
    let p = e.create_project("Evidence").unwrap();
    let d = e.commit_direction(p.id, brief()).unwrap();
    let a = e.create_asset(p.id, "Draft", SVG).unwrap();
    let b = e.create_asset(p.id, "Other", SVG).unwrap();
    let preview = e.render(a.id, None).unwrap();
    assert!(
        e.record_design_review(b.id, None, review(d.id, preview.clone()))
            .is_err()
    );
    let mut input = review(d.id, preview.clone());
    input.findings.pop();
    assert!(e.record_design_review(a.id, None, input).is_err());
    let mut input = review(d.id, preview.clone());
    input.findings[0].verdict = Verdict::Fail;
    assert!(!e.record_design_review(a.id, None, input).unwrap().eligible);
    assert!(e.export(a.id, None).is_err());
    let mut input = review(d.id, preview.clone());
    input.findings[1].verdict = Verdict::NotEvaluated;
    assert!(!e.record_design_review(a.id, None, input).unwrap().eligible);
    let mut input = review(d.id, preview.clone());
    input
        .unresolved
        .push("Typeface remains unreadable at actual target size".into());
    assert!(!e.record_design_review(a.id, None, input).unwrap().eligible);
    e.record_design_review(a.id, None, review(d.id, preview.clone()))
        .unwrap();
    e.modify(
        a.id,
        a.head,
        &SVG.replace("#62e8ff", "#a2ffcb"),
        "Change actual palette",
    )
    .unwrap();
    assert!(e.export(a.id, None).is_err());
    assert!(e.export(a.id, Some(a.head)).is_ok());
    std::fs::write(&preview.path, b"tampered PNG").unwrap();
    assert!(e.export(a.id, Some(a.head)).is_err());
}
#[test]
fn unapproved_previews_remain_explicit_drafts() {
    let dir = tempfile::tempdir().unwrap();
    let mut e = Engine::open(dir.path()).unwrap();
    let p = e.create_project("Draft workflow").unwrap();
    let a = e.create_asset(p.id, "Draft", SVG).unwrap();
    assert!(
        e.export_draft(a.id, None)
            .unwrap()
            .iter()
            .all(|a| a.quality_state == "DRAFT_NOT_APPROVED")
    );
    let job = e
        .submit_job(a.id, None, JobKind::DraftExport, 60000)
        .unwrap();
    let lease = e.claim_job().unwrap().unwrap();
    let result = e.execute_job(job.id, lease.token).unwrap();
    assert_eq!(result.state, JobState::Succeeded);
    assert!(
        result
            .artifacts
            .iter()
            .all(|a| a.quality_state == "DRAFT_NOT_APPROVED")
    );
}
