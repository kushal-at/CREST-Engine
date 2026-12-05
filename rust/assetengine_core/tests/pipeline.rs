use assetengine_core::{Engine, Error, validate};
use uuid::Uuid;

const SVG: &str = include_str!("../examples/inventory-icon.svg");

#[test]
fn persistent_round_trip_and_immutable_rollback() {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Test project").unwrap();
    let asset = engine.create_asset(project.id, "Crystal", SVG).unwrap();
    assert_eq!(engine.validate(asset.id, None).unwrap().status, "PASS");
    let preview = engine.render(asset.id, None).unwrap();
    let png = std::fs::read(&preview.path).unwrap();
    assert_eq!(&png[..8], b"\x89PNG\r\n\x1a\n");
    assert_eq!(u32::from_be_bytes(png[16..20].try_into().unwrap()), 256);
    assert_eq!(u32::from_be_bytes(png[20..24].try_into().unwrap()), 256);
    let changed = SVG.replace("#62e8ff", "#a2ffcb");
    let revision = engine
        .modify(asset.id, asset.head, &changed, "Mint highlight")
        .unwrap();
    assert_eq!(revision.parent, Some(asset.head));
    assert!(matches!(
        engine.modify(asset.id, asset.head, SVG, "Stale write"),
        Err(Error::Conflict { .. })
    ));
    assert_eq!(
        engine.compare(asset.id, asset.head, revision.id).unwrap()["source_changed"],
        true
    );
    assert_eq!(
        engine.revision(asset.id, Some(asset.head)).unwrap().svg,
        SVG
    );
    let exports = engine.export_draft(asset.id, None).unwrap();
    assert_eq!(exports.len(), 2);
    assert_eq!(std::fs::read_to_string(&exports[0].path).unwrap(), changed);
    let restored = engine.rollback(asset.id, revision.id, asset.head).unwrap();
    assert_eq!(restored.svg, SVG);
    assert_ne!(restored.id, asset.head);
    drop(engine);
    let engine = Engine::open(dir.path()).unwrap();
    assert_eq!(engine.project(project.id).unwrap().name, "Test project");
    assert_eq!(engine.history(asset.id).unwrap().len(), 3);
    assert_eq!(engine.revision(asset.id, None).unwrap().id, restored.id);
}

#[test]
fn rejected_changes_do_not_mutate_history() {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Test").unwrap();
    let asset = engine.create_asset(project.id, "A", SVG).unwrap();
    assert!(
        engine
            .modify(asset.id, asset.head, "<svg>", "Broken source")
            .is_err()
    );
    assert_eq!(engine.history(asset.id).unwrap().len(), 1);
    assert!(matches!(
        engine.asset(Uuid::new_v4()),
        Err(Error::NotFound(_))
    ));
    let other = engine.create_asset(project.id, "B", SVG).unwrap();
    assert!(engine.revision(other.id, Some(asset.head)).is_err());
    assert!(engine.create_project("").is_err());
}

#[test]
fn independent_connections_reject_lost_updates() {
    let dir = tempfile::tempdir().unwrap();
    let mut a = Engine::open(dir.path()).unwrap();
    let mut b = Engine::open(dir.path()).unwrap();
    let project = a.create_project("Concurrent").unwrap();
    let asset = a.create_asset(project.id, "A", SVG).unwrap();
    a.modify(asset.id, asset.head, SVG, "First writer").unwrap();
    assert!(matches!(
        b.modify(asset.id, asset.head, SVG, "Second writer"),
        Err(Error::Conflict { .. })
    ));
}

#[test]
fn security_policy_and_resource_budgets() {
    let rejected = [
        "<script/>",
        "<image href='file:///private.png'/>",
        "<foreignObject/>",
        "<text>Missing fonts</text>",
        "<style>rect{fill:red}</style>",
        "<rect onclick='alert(1)'/>",
        "<rect fill='url(https://example.com/a)'/>",
        "<rect fill='URL(https://example.com/a)'/>",
        "<rect style='fill:red'/>",
    ];
    for content in rejected {
        let source = format!(
            "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'>{content}</svg>"
        );
        assert_eq!(validate(&source).status, "FAIL", "accepted {content}");
    }
    assert_eq!(
        validate(
            "<!DOCTYPE svg [<!ENTITY x 'x'>]><svg xmlns='http://www.w3.org/2000/svg'>&x;</svg>"
        )
        .status,
        "FAIL"
    );
    assert_eq!(
        validate("<svg xmlns='http://www.w3.org/2000/svg' width='4096' height='4096'/>").status,
        "FAIL"
    );
    assert_eq!(validate(&" ".repeat(1024 * 1024 + 1)).status, "FAIL");
    let result = validate(SVG);
    assert_eq!(result.status, "PASS");
    assert_eq!(result.diagnostics[1].status, "NOT_EVALUATED");
}
