use assetengine_core::design::{self, DesignBrief, ReviewInput};
use assetengine_core::scene::{
    Biome, Projection, SceneDocument, SceneLayer, SceneSpec, find_path, generate_scene,
    render_scene, scene_atlas, validate_scene,
};
use assetengine_core::ui::{UiSpec, generate_ui, ui_catalog, ui_tokens};
use assetengine_core::{
    Archetype, StructuredKind,
    combat::{
        CombatSpec, combat_catalog, generate_effect_atlas, generate_motion_atlas,
        generate_weapon_atlas, render_combat_frame, simulate_combat,
    },
};
use assetengine_core::{
    Engine, Error, JobKind, JobState, Result, SpriteSpec, generate_sprite_sheet,
};
use serde::Deserialize;
use serde_json::{Value, json};
use uuid::Uuid;
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct BriefArgs {
    project_id: Uuid,
    brief: DesignBrief,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ReviewArgs {
    asset_id: Uuid,
    revision_id: Option<Uuid>,
    review: ReviewInput,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct UiArgs {
    project_id: Uuid,
    name: String,
    spec: UiSpec,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct SceneArgs {
    project_id: Uuid,
    name: String,
    spec: SceneSpec,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct SceneRenderArgs {
    asset_id: Uuid,
    revision_id: Option<Uuid>,
    #[serde(default)]
    layer: SceneLayer,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ScenePathArgs {
    asset_id: Uuid,
    revision_id: Option<Uuid>,
    start: [u32; 2],
    end: [u32; 2],
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct SceneAtlasArgs {
    project_id: Uuid,
    name: String,
    biome: Biome,
    projection: Projection,
    #[serde(default)]
    props: bool,
}

fn read_scene(engine: &Engine, id: Uuid, rev: Option<Uuid>) -> Result<SceneDocument> {
    if engine.asset(id)?.asset_type != "scene" {
        return Err(Error::Invalid("expected scene asset".into()));
    }
    let scene = serde_json::from_value(engine.document(id, rev)?.content)?;
    validate_scene(&scene)?;
    Ok(scene)
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct CombatArgs {
    project_id: Uuid,
    name: String,
    spec: CombatSpec,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct CombatFrameArgs {
    asset_id: Uuid,
    revision_id: Option<Uuid>,
    tick: u32,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct AtlasArgs {
    project_id: Uuid,
    name: String,
    kind: AtlasKind,
    archetype: Option<Archetype>,
}
#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum AtlasKind {
    Effects,
    Weapons,
    Motions,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct EmptyArgs {}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ProjectArgs {
    name: String,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ProjectId {
    project_id: Uuid,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct CreateArgs {
    project_id: Uuid,
    name: String,
    svg: String,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct SpriteArgs {
    project_id: Uuid,
    name: String,
    spec: SpriteSpec,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct AssetArgs {
    asset_id: Uuid,
    revision_id: Option<Uuid>,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct HistoryArgs {
    asset_id: Uuid,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ModifyArgs {
    asset_id: Uuid,
    expected_revision: Uuid,
    svg: String,
    message: String,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct RollbackArgs {
    asset_id: Uuid,
    expected_revision: Uuid,
    target_revision: Uuid,
}
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct CompareArgs {
    asset_id: Uuid,
    left_revision: Uuid,
    right_revision: Uuid,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct SubmitJobArgs {
    asset_id: Uuid,
    revision_id: Option<Uuid>,
    kind: JobKind,
    #[serde(default = "default_timeout")]
    timeout_ms: u32,
}
fn default_timeout() -> u32 {
    30_000
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct JobArgs {
    job_id: Uuid,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ListJobsArgs {
    state: Option<JobState>,
}

fn args<T: serde::de::DeserializeOwned>(value: Value) -> Result<T> {
    serde_json::from_value(value).map_err(|e| Error::Invalid(e.to_string()))
}

pub fn call(engine: &mut Engine, name: &str, input: Value) -> Result<Value> {
    // Every supported agent-facing authoring path selects context/direction before generation.
    if matches!(
        name,
        "assetengine_ui_generate"
            | "assetengine_scene_generate"
            | "assetengine_scene_atlas"
            | "assetengine_combat_assets"
            | "assetengine_combat_simulate"
            | "assetengine_sprites_generate"
            | "assetengine_asset_create"
    ) {
        let project = input
            .get("project_id")
            .and_then(Value::as_str)
            .and_then(|s| Uuid::parse_str(s).ok())
            .ok_or_else(|| Error::Invalid("project_id must be a UUID".into()))?;
        engine.design_direction(project)?;
    }
    if matches!(
        name,
        "assetengine_asset_modify"
            | "assetengine_asset_rollback"
            | "assetengine_scene_render"
            | "assetengine_combat_frame"
    ) {
        let id = input
            .get("asset_id")
            .and_then(Value::as_str)
            .and_then(|s| Uuid::parse_str(s).ok())
            .ok_or_else(|| Error::Invalid("asset_id must be a UUID".into()))?;
        engine.design_direction(engine.asset(id)?.project_id)?;
    }
    Ok(match name {
        "assetengine_design_protocol" => {
            let _: EmptyArgs = args(input)?;
            json!({"protocol":design::PROTOCOL,"protocol_id":"UNSLOP","strict":true,"gates":design::GATES,"brief_schema":design::brief_schema(),"review_schema":design::review_schema(),"limits":"Recorded research/subjective judgment are attributed, not independently proven. No style is universally banned. Fixed generators remain fixed-style and require a suitability justification."})
        }
        "assetengine_design_commit" => {
            let a: BriefArgs = args(input)?;
            json!({"direction":engine.commit_direction(a.project_id,a.brief)?})
        }
        "assetengine_design_direction" => {
            let a: ProjectId = args(input)?;
            json!({"direction":engine.design_direction(a.project_id)?})
        }
        "assetengine_design_review" => {
            let a: ReviewArgs = args(input)?;
            json!({"review":engine.record_design_review(a.asset_id,a.revision_id,a.review)?})
        }
        "assetengine_asset_preview" => {
            let a: AssetArgs = args(input)?;
            let kind = engine.asset(a.asset_id)?.asset_type;
            let artifacts = match kind.as_str() {
                "svg" => engine.export_draft(a.asset_id, a.revision_id)?,
                "scene" => assetengine_core::scene::export_scene_preview(
                    engine,
                    a.asset_id,
                    a.revision_id,
                )?,
                "combat_replay" => assetengine_core::combat::export_combat_preview(
                    engine,
                    a.asset_id,
                    a.revision_id,
                )?,
                _ => return Err(Error::Invalid("unsupported preview asset type".into())),
            };
            json!({"quality_state":"DRAFT_NOT_APPROVED","artifacts":artifacts})
        }
        "assetengine_ui_catalog" => {
            let _: EmptyArgs = args(input)?;
            json!({"catalog":ui_catalog(),"tokens":ui_tokens()})
        }
        "assetengine_ui_generate" => {
            let a: UiArgs = args(input)?;
            let generated = generate_ui(a.spec)?;
            let asset = engine.create_asset(a.project_id, &a.name, &generated.svg)?;
            json!({"asset":asset,"component":generated.definition})
        }
        "assetengine_scene_generate" => {
            let a: SceneArgs = args(input)?;
            let scene = generate_scene(a.spec)?;
            let route = if scene.spec.projection == Projection::TopDown {
                find_path(&scene, scene.spawn, scene.exit)?
            } else {
                None
            };
            let summary = json!({"dimensions":scene.dimensions,"projection":scene.spec.projection,"biome":scene.spec.biome,"props":scene.props.len(),"actors":scene.actors.len(),"spawn":scene.spawn,"exit":scene.exit,"route_cells":route.map(|p|p.len())});
            let asset = engine.create_document(
                a.project_id,
                &a.name,
                StructuredKind::Scene,
                serde_json::to_value(scene)?,
            )?;
            json!({"asset":asset,"summary":summary})
        }
        "assetengine_scene_read" => {
            let a: AssetArgs = args(input)?;
            read_scene(engine, a.asset_id, a.revision_id)?;
            json!({"document":engine.document(a.asset_id,a.revision_id)?})
        }
        "assetengine_scene_render" => {
            let a: SceneRenderArgs = args(input)?;
            let scene = read_scene(engine, a.asset_id, a.revision_id)?;
            let source = render_scene(&scene, a.layer)?;
            let project = engine.asset(a.asset_id)?.project_id;
            let asset = engine.create_asset(project, "Scene layer", &source)?;
            json!({"asset":asset,"source_asset":a.asset_id,"layer":a.layer})
        }
        "assetengine_scene_path" => {
            let a: ScenePathArgs = args(input)?;
            let scene = read_scene(engine, a.asset_id, a.revision_id)?;
            json!({"path":find_path(&scene,a.start,a.end)?})
        }
        "assetengine_scene_atlas" => {
            let a: SceneAtlasArgs = args(input)?;
            let atlas = scene_atlas(a.biome, a.projection, a.props);
            let asset = engine.create_asset(a.project_id, &a.name, &atlas.svg)?;
            json!({"asset":asset,"atlas":atlas.metadata})
        }
        "assetengine_scene_catalog" => {
            let _: EmptyArgs = args(input)?;
            json!({"catalog":{"projections":["top_down","side_view"],"biomes":["forest","desert","snow","volcanic"],"daytimes":["dawn","day","dusk","night"],"tiles":assetengine_core::scene::TILES,"props":assetengine_core::scene::PROPS,"layers":["composite","background","far","mid","terrain","objects","actors"],"tile_sizes":[32,48],"generation":"deterministic seeded integer value noise"}})
        }
        "assetengine_combat_catalog" => {
            let _: EmptyArgs = args(input)?;
            json!({"catalog":combat_catalog()})
        }
        "assetengine_combat_simulate" => {
            let a: CombatArgs = args(input)?;
            let replay = simulate_combat(a.spec)?;
            let mut counts = std::collections::BTreeMap::<String, u32>::new();
            for event in &replay.events {
                *counts.entry(event.kind.clone()).or_default() += 1;
            }
            let summary = json!({"snapshots":replay.snapshots.len(),"duration_ms":(replay.snapshots.len()-1) as u32*replay.tick_ms,"outcome":replay.outcome,"winner":replay.winner,"event_counts":counts});
            let asset = engine.create_document(
                a.project_id,
                &a.name,
                StructuredKind::CombatReplay,
                serde_json::to_value(replay)?,
            )?;
            json!({"asset":asset,"summary":summary})
        }
        "assetengine_combat_read" => {
            let a: AssetArgs = args(input)?;
            engine.combat_replay(a.asset_id, a.revision_id)?;
            json!({"document":engine.document(a.asset_id,a.revision_id)?})
        }
        "assetengine_combat_frame" => {
            let a: CombatFrameArgs = args(input)?;
            let doc = engine.document(a.asset_id, a.revision_id)?;
            let replay = engine.combat_replay(a.asset_id, Some(doc.id))?;
            let svg = render_combat_frame(&replay, a.tick)?;
            let project = engine.asset(a.asset_id)?.project_id;
            let asset = engine.create_asset(project, &format!("Combat frame {}", a.tick), &svg)?;
            json!({"asset":asset,"source_asset":a.asset_id,"source_revision":doc.id,"tick":a.tick})
        }
        "assetengine_combat_assets" => {
            let a: AtlasArgs = args(input)?;
            let atlas = match a.kind {
                AtlasKind::Effects => generate_effect_atlas(),
                AtlasKind::Weapons => generate_weapon_atlas(),
                AtlasKind::Motions => {
                    generate_motion_atlas(a.archetype.unwrap_or(Archetype::Knight))
                }
            };
            let asset = engine.create_asset(a.project_id, &a.name, &atlas.svg)?;
            json!({"asset":asset,"atlas":{"frames":atlas.frames,"pivot":atlas.pivot,"dimensions":atlas.dimensions}})
        }
        "assetengine_sprites_generate" => {
            let a: SpriteArgs = args(input)?;
            let sheet = generate_sprite_sheet(a.spec)?;
            let asset = engine.create_asset(a.project_id, &a.name, &sheet.svg)?;
            json!({"asset":asset,"sprite_sheet":sheet.metadata})
        }
        "assetengine_job_submit" => {
            let a: SubmitJobArgs = args(input)?;
            json!({"job":engine.submit_job(a.asset_id,a.revision_id,a.kind,a.timeout_ms)?})
        }
        "assetengine_job_status" => {
            let a: JobArgs = args(input)?;
            json!({"job":engine.job(a.job_id)?})
        }
        "assetengine_job_cancel" => {
            let a: JobArgs = args(input)?;
            json!({"job":engine.cancel_job(a.job_id)?})
        }
        "assetengine_job_list" => {
            let a: ListJobsArgs = args(input)?;
            json!({"jobs":engine.jobs(a.state)?})
        }
        "assetengine_project_create" => {
            let a: ProjectArgs = args(input)?;
            json!({"project":engine.create_project(&a.name)?})
        }
        "assetengine_project_open" => {
            let a: ProjectId = args(input)?;
            json!({"project":engine.project(a.project_id)?})
        }
        "assetengine_asset_create" => {
            let a: CreateArgs = args(input)?;
            json!({"asset":engine.create_asset(a.project_id, &a.name, &a.svg)?})
        }
        "assetengine_asset_modify" => {
            let a: ModifyArgs = args(input)?;
            json!({"revision":engine.modify(a.asset_id,a.expected_revision,&a.svg,&a.message)?})
        }
        "assetengine_asset_history" => {
            let a: HistoryArgs = args(input)?;
            json!({"revisions":engine.history(a.asset_id)?})
        }
        "assetengine_asset_rollback" => {
            let a: RollbackArgs = args(input)?;
            json!({"revision":engine.rollback(a.asset_id,a.expected_revision,a.target_revision)?})
        }
        "assetengine_asset_compare" => {
            let a: CompareArgs = args(input)?;
            engine.compare(a.asset_id, a.left_revision, a.right_revision)?
        }
        "assetengine_asset_inspect"
        | "assetengine_asset_read"
        | "assetengine_asset_render"
        | "assetengine_asset_validate"
        | "assetengine_asset_export" => {
            let a: AssetArgs = args(input)?;
            match name {
                "assetengine_asset_inspect" => engine.inspect(a.asset_id, a.revision_id)?,
                "assetengine_asset_read" => {
                    json!({"revision":engine.revision(a.asset_id,a.revision_id)?})
                }
                "assetengine_asset_render" => {
                    json!({"artifact":engine.render(a.asset_id,a.revision_id)?})
                }
                "assetengine_asset_validate" => {
                    json!({"validation":engine.validate(a.asset_id,a.revision_id)?})
                }
                _ => json!({"artifacts":engine.export(a.asset_id,a.revision_id)?}),
            }
        }
        _ => return Err(Error::Invalid(format!("unknown tool {name}"))),
    })
}

pub fn definitions() -> Vec<Value> {
    let id = json!({"type":"string","format":"uuid"});
    let text = json!({"type":"string","minLength":1,"maxLength":256});
    let svg = json!({"type":"string","maxLength":1048576});
    let asset = json!({"asset_id":id,"revision_id":id});
    let definitions = vec![
        (
            "assetengine_design_protocol",
            "Read complete mandatory UNSLOP protocol and workflow schemas. Use before every design task.",
            json!({}),
            vec![],
            "protocol",
            true,
        ),
        (
            "assetengine_design_commit",
            "Commit one justified style/direction after context, two concise critiques, research and three distinct concepts. Invalidates prior reviews.",
            json!({"project_id":id,"brief":design::brief_schema()}),
            vec!["project_id", "brief"],
            "direction",
            false,
        ),
        (
            "assetengine_design_direction",
            "Read current committed context and selected style/direction",
            json!({"project_id":id}),
            vec!["project_id"],
            "direction",
            true,
        ),
        (
            "assetengine_design_review",
            "Record revision-specific inspection and fourteen evidence-backed final quality gates. Significant failures block final export.",
            json!({"asset_id":id,"revision_id":id,"review":design::review_schema()}),
            vec!["asset_id", "review"],
            "review",
            false,
        ),
        (
            "assetengine_asset_preview",
            "Export unapproved intermediate SVG/PNG or scene/combat previews for actual visual inspection. Never a final delivery.",
            asset.clone(),
            vec!["asset_id"],
            "quality_state",
            false,
        ),
        (
            "assetengine_ui_catalog",
            "List original shooter UI components, sizes, slice insets, states and design tokens",
            json!({}),
            vec![],
            "catalog",
            true,
        ),
        (
            "assetengine_ui_generate",
            "Generate a native shooter UI SVG with outlined typography; query ui_catalog for component IDs",
            json!({"project_id":id,"name":text,"spec":{"type":"object","additionalProperties":false,"required":["component"],"properties":{"component":{"type":"string"},"state":{"enum":["normal","hover","pressed","focus","disabled","active","warning","cooldown","empty"],"default":"normal"},"preview":{"type":"boolean","default":false},"no_text":{"type":"boolean","default":false}}}}),
            vec!["project_id", "name", "spec"],
            "asset",
            false,
        ),
        (
            "assetengine_scene_catalog",
            "List supported terrain, projections, biomes, scene props and layers",
            json!({}),
            vec![],
            "catalog",
            true,
        ),
        (
            "assetengine_scene_generate",
            "Create a seeded top-down or side-view terrain/scene document with tile collisions and object/actor placement",
            json!({"project_id":id,"name":text,"spec":scene_spec_schema()}),
            vec!["project_id", "name", "spec"],
            "asset",
            false,
        ),
        (
            "assetengine_scene_read",
            "Read a scene specification, tile/collision grids, placements and spawn/exit cells",
            asset.clone(),
            vec!["asset_id"],
            "document",
            true,
        ),
        (
            "assetengine_scene_render",
            "Create a normal editable SVG asset from a scene or one scene layer",
            json!({"asset_id":id,"revision_id":id,"layer":{"enum":["composite","background","far","mid","terrain","objects","actors"],"default":"composite"}}),
            vec!["asset_id"],
            "asset",
            false,
        ),
        (
            "assetengine_scene_path",
            "Find a four-neighbor collision-aware top-down route; rejects side-view platform navigation",
            json!({"asset_id":id,"revision_id":id,"start":{"type":"array","items":{"type":"integer","minimum":0},"minItems":2,"maxItems":2},"end":{"type":"array","items":{"type":"integer","minimum":0},"minItems":2,"maxItems":2}}),
            vec!["asset_id", "start", "end"],
            "path",
            true,
        ),
        (
            "assetengine_scene_atlas",
            "Create reusable terrain autotile variants or a transparent prop atlas for a biome/projection",
            json!({"project_id":id,"name":text,"biome":{"enum":["forest","desert","snow","volcanic"]},"projection":{"enum":["top_down","side_view"]},"props":{"type":"boolean","default":false}}),
            vec!["project_id", "name", "biome", "projection"],
            "asset",
            false,
        ),
        (
            "assetengine_combat_catalog",
            "List built-in weapons, configurable move definitions, effects and motion clips",
            json!({}),
            vec![],
            "catalog",
            true,
        ),
        (
            "assetengine_combat_simulate",
            "Run a bounded deterministic team fight and persist its replay as a versioned structured asset",
            json!({"project_id":id,"name":text,"spec":combat_spec_schema()}),
            vec!["project_id", "name", "spec"],
            "asset",
            false,
        ),
        (
            "assetengine_combat_read",
            "Read a persisted combat replay, its input specification, snapshots and events",
            asset.clone(),
            vec!["asset_id"],
            "document",
            true,
        ),
        (
            "assetengine_combat_frame",
            "Create an editable SVG asset for a tick of a persisted combat replay",
            json!({"asset_id":id,"revision_id":id,"tick":{"type":"integer","minimum":0,"maximum":400}}),
            vec!["asset_id", "tick"],
            "asset",
            false,
        ),
        (
            "assetengine_combat_assets",
            "Generate native effects, weapons or character movement atlases; returns cell/timing metadata",
            json!({"project_id":id,"name":text,"kind":{"enum":["effects","weapons","motions"]},"archetype":{"enum":["knight","elf_ranger","fire_mage","dwarf_guardian","orc_rogue"]}}),
            vec!["project_id", "name", "kind"],
            "asset",
            false,
        ),
        (
            "assetengine_sprites_generate",
            "Procedurally create an editable fantasy character sheet with 32 frames: idle, walk, attack, ability. Returns asset and frame metadata. No AI provider is used.",
            json!({"project_id":id,"name":text,"spec":{"type":"object","additionalProperties":false,"required":["archetype"],
                "properties":{"archetype":{"type":"string","enum":["knight","elf_ranger","fire_mage","dwarf_guardian","orc_rogue"]},
                "frame_size":{"type":"integer","enum":[64,128,256],"default":128}}}}),
            vec!["project_id", "name", "spec"],
            "asset",
            false,
        ),
        (
            "assetengine_job_submit",
            "Queue a render/export of a pinned revision; MCP workers execute in the background",
            json!({"asset_id":id,"revision_id":id,"kind":{"type":"string","enum":["render","export","combat_export","scene_export","draft_export","combat_preview","scene_preview"]},"timeout_ms":{"type":"integer","minimum":1,"maximum":60000,"default":30000}}),
            vec!["asset_id", "kind"],
            "job",
            false,
        ),
        (
            "assetengine_job_status",
            "Read persisted job state, stage progress, errors and published artifact paths",
            json!({"job_id":id}),
            vec!["job_id"],
            "job",
            true,
        ),
        (
            "assetengine_job_cancel",
            "Cancel queued/running work and fence result publication; terminal jobs are unchanged",
            json!({"job_id":id}),
            vec!["job_id"],
            "job",
            false,
        ),
        (
            "assetengine_job_list",
            "List up to 100 recent jobs, optionally filtered by state",
            json!({"state":{"type":"string","enum":["queued","running","cancel_requested","succeeded","failed","cancelled","timed_out"]}}),
            vec![],
            "jobs",
            true,
        ),
        (
            "assetengine_project_create",
            "Create a persistent project",
            json!({"name":text}),
            vec!["name"],
            "project",
            false,
        ),
        (
            "assetengine_project_open",
            "Read a project by ID",
            json!({"project_id":id}),
            vec!["project_id"],
            "project",
            true,
        ),
        (
            "assetengine_asset_create",
            "Create a validated static SVG with its initial revision",
            json!({"project_id":id,"name":text,"svg":svg}),
            vec!["project_id", "name", "svg"],
            "asset",
            false,
        ),
        (
            "assetengine_asset_modify",
            "Replace SVG source with optimistic revision control",
            json!({"asset_id":id,"expected_revision":id,"svg":svg,"message":text}),
            vec!["asset_id", "expected_revision", "svg", "message"],
            "revision",
            false,
        ),
        (
            "assetengine_asset_read",
            "Read immutable SVG source and provenance",
            asset.clone(),
            vec!["asset_id"],
            "revision",
            true,
        ),
        (
            "assetengine_asset_inspect",
            "Inspect source dimensions, current head and selected revision",
            asset.clone(),
            vec!["asset_id"],
            "asset",
            true,
        ),
        (
            "assetengine_asset_render",
            "Render the selected revision to a real PNG artifact",
            asset.clone(),
            vec!["asset_id"],
            "artifact",
            false,
        ),
        (
            "assetengine_asset_validate",
            "Run deterministic SVG validation; visual quality is not evaluated",
            asset.clone(),
            vec!["asset_id"],
            "validation",
            true,
        ),
        (
            "assetengine_asset_export",
            "Export the selected revision as SVG and PNG files",
            asset,
            vec!["asset_id"],
            "artifacts",
            false,
        ),
        (
            "assetengine_asset_history",
            "List immutable revisions newest first",
            json!({"asset_id":id}),
            vec!["asset_id"],
            "revisions",
            true,
        ),
        (
            "assetengine_asset_compare",
            "Compare source hashes and dimensions; no subjective score",
            json!({"asset_id":id,"left_revision":id,"right_revision":id}),
            vec!["asset_id", "left_revision", "right_revision"],
            "source_changed",
            true,
        ),
        (
            "assetengine_asset_rollback",
            "Restore an earlier source as a new revision",
            json!({"asset_id":id,"expected_revision":id,"target_revision":id}),
            vec!["asset_id", "expected_revision", "target_revision"],
            "revision",
            false,
        ),
    ];
    definitions.into_iter().map(|(name, description, properties, required, output, read)| {
        json!({"name":name,"description":description,
            "inputSchema":{"type":"object","properties":properties,"required":required,"additionalProperties":false},
            "outputSchema":output_schema(output),
            "annotations":{"readOnlyHint":read,"destructiveHint":false,"openWorldHint":false},
            "_meta":{"assetengine/schemaVersion":1,"assetengine/permission":if read {"project:read"} else {"project:write"},
                "assetengine/execution":if name == "assetengine_job_submit" {"durable-background-job"} else {"synchronous-bounded-local"},
                "assetengine/cancellation":name == "assetengine_job_submit"}})
    }).collect()
}

fn output_schema(output: &str) -> Value {
    let id = json!({"type":"string","format":"uuid"});
    let job = json!({
        "type":"object","additionalProperties":false,
        "required":["schema_version","id","asset_id","revision_id","kind","state","created_at_ms","updated_at_ms","timeout_ms","deadline_ms","progress","artifacts","error"],
        "properties":{
            "schema_version":{"const":1},"id":id,"asset_id":id,"revision_id":id,
            "kind":{"enum":["render","export","combat_export","scene_export","draft_export","combat_preview","scene_preview"]},
            "state":{"enum":["queued","running","cancel_requested","succeeded","failed","cancelled","timed_out"]},
            "created_at_ms":{"type":"integer"},"updated_at_ms":{"type":"integer"},
            "timeout_ms":{"type":"integer","minimum":1,"maximum":60000},
            "deadline_ms":{"type":["integer","null"]},"progress":{"enum":[0,10,100]},
            "artifacts":{"type":"array","items":{
                "type":"object","additionalProperties":false,
                "required":["revision_id","path","media_type","sha256","bytes"],
                "properties":{"quality_state":{"enum":["DRAFT_NOT_APPROVED","REVIEWED"]},"revision_id":id,"path":{"type":"string"},"media_type":{"enum":["image/png","image/svg+xml","application/json","image/gif","text/html","text/csv"]},
                    "sha256":{"type":"string","pattern":"^[0-9a-f]{64}$"},"bytes":{"type":"integer","minimum":0}}
            }},
            "error":{"anyOf":[{"type":"null"},{"type":"object","additionalProperties":false,"required":["code","message"],
                "properties":{"code":{"type":"string"},"message":{"type":"string"}}}]}
        }
    });
    match output {
        "job" => {
            json!({"type":"object","required":["job"],"properties":{"job":job},"additionalProperties":false})
        }
        "jobs" => {
            json!({"type":"object","required":["jobs"],"properties":{"jobs":{"type":"array","maxItems":100,"items":job}},"additionalProperties":false})
        }
        _ => json!({"type":"object","required":[output]}),
    }
}

fn combat_spec_schema() -> Value {
    let point = json!({"type":"object","additionalProperties":false,"required":["x","y"],"properties":{"x":{"type":"integer","minimum":40,"maximum":600},"y":{"type":"integer","minimum":130,"maximum":336}}});
    let slug = json!({"type":"string","pattern":"^[A-Za-z0-9_]{1,32}$"});
    let fighter = json!({"type":"object","additionalProperties":false,"required":["id","team","archetype","position"],"properties":{
        "id":slug,"team":{"type":"integer","minimum":0,"maximum":3},"archetype":{"enum":["knight","elf_ranger","fire_mage","dwarf_guardian","orc_rogue"]},"position":point,
        "health":{"type":"integer","minimum":1,"maximum":500,"default":120},"speed":{"type":"integer","minimum":1,"maximum":16,"default":5},"armor":{"type":"integer","minimum":0,"maximum":40,"default":0},"controller":{"enum":["scripted","aggressive","support"],"default":"scripted"}}});
    let action = json!({"oneOf":[
        {"type":"object","additionalProperties":false,"required":["type","destination"],"properties":{"type":{"const":"move"},"destination":point}},
        {"type":"object","additionalProperties":false,"required":["type"],"properties":{"type":{"const":"stop"}}},
        {"type":"object","additionalProperties":false,"required":["type","move_id"],"properties":{"type":{"const":"use_move"},"move_id":slug,"target":slug,"destination":point}}
    ]});
    // Custom move keys are the same typed definitions returned by combat_catalog.
    let custom = json!({"type":"object","additionalProperties":false,
        "required":["id","kind","weapon","damage","range","radius","windup","recovery","cooldown","stamina","projectile_speed","knockback","stun","duration","effect"],
        "properties":{"id":slug,"kind":{"enum":["melee","projectile","area","guard","heal","dash"]},"weapon":{"enum":[null,"sword","bow","staff","hammer","daggers"]},
            "damage":{"type":"integer","minimum":0,"maximum":200},"range":{"type":"integer","minimum":1,"maximum":600},"radius":{"type":"integer","minimum":0,"maximum":200},
            "windup":{"type":"integer","minimum":1,"maximum":40},"recovery":{"type":"integer","minimum":0,"maximum":80},"cooldown":{"type":"integer","minimum":0,"maximum":200},
            "stamina":{"type":"integer","minimum":0,"maximum":100},"projectile_speed":{"type":"integer","minimum":0,"maximum":100},"knockback":{"type":"integer","minimum":0,"maximum":40},
            "stun":{"type":"integer","minimum":0,"maximum":20},"duration":{"type":"integer","minimum":1,"maximum":100},"effect":{"enum":["slash","fire","spark","shockwave","heal","shield","smoke","arrow"]}}});
    json!({"type":"object","additionalProperties":false,"required":["fighters"],"properties":{"fighters":{"type":"array","minItems":2,"maxItems":8,"items":fighter},"max_ticks":{"type":"integer","minimum":1,"maximum":400,"default":200},"commands":{"type":"array","maxItems":256,"items":{"type":"object","additionalProperties":false,"required":["tick","actor","action"],"properties":{"tick":{"type":"integer","minimum":0,"maximum":399},"actor":slug,"action":action}}},"moves":{"type":"array","maxItems":24,"items":custom}}})
}

fn scene_spec_schema() -> Value {
    let cell =
        json!({"type":"array","items":{"type":"integer","minimum":0},"minItems":2,"maxItems":2});
    let prop = json!({"enum":["tree","rock","bush","house","ruins","campfire","crystal","chest","flowers"]});
    let tile =
        json!({"enum":["air","grass","sand","snow","ash","water","lava","cliff","path","bridge"]});
    json!({"type":"object","additionalProperties":false,"required":["projection","biome","seed"],"properties":{
        "projection":{"enum":["top_down","side_view"]},"biome":{"enum":["forest","desert","snow","volcanic"]},"seed":{"type":"integer","minimum":0,"maximum":4294967295u64},
        "columns":{"type":"integer","minimum":16,"maximum":48,"default":32},"rows":{"type":"integer","minimum":12,"maximum":32,"default":20},"tile_size":{"enum":[32,48],"default":32},"density":{"type":"integer","minimum":0,"maximum":128,"default":64},
        "daytime":{"enum":["dawn","day","dusk","night"],"default":"day"},
        "props":{"type":"array","maxItems":64,"items":{"type":"object","additionalProperties":false,"required":["kind","cell"],"properties":{"kind":prop,"cell":cell}}},
        "actors":{"type":"array","maxItems":8,"items":{"type":"object","additionalProperties":false,"required":["archetype","cell"],"properties":{"archetype":{"enum":["knight","elf_ranger","fire_mage","dwarf_guardian","orc_rogue"]},"cell":cell,"facing":{"enum":[-1,1],"default":1}}}},
        "overrides":{"type":"array","maxItems":256,"items":{"type":"object","additionalProperties":false,"required":["cell","tile"],"properties":{"cell":cell,"tile":tile}}}
    }})
}

#[cfg(test)]
mod policy_tests {
    use super::*;
    #[test]
    fn every_generation_gateway_requires_direction_before_authoring() {
        let root = tempfile::tempdir().unwrap();
        let mut e = Engine::open(root.path()).unwrap();
        let p = e.create_project("No automatic style").unwrap();
        for name in [
            "ui_generate",
            "scene_generate",
            "scene_atlas",
            "combat_assets",
            "combat_simulate",
            "sprites_generate",
            "asset_create",
        ] {
            let error = call(
                &mut e,
                &format!("assetengine_{name}"),
                json!({"project_id":p.id}),
            )
            .unwrap_err();
            assert_eq!(error.code(), "DESIGN_POLICY_REQUIRED", "{name}");
        }
        let policy = call(&mut e, "assetengine_design_protocol", json!({})).unwrap();
        assert!(
            policy["protocol"]
                .as_str()
                .unwrap()
                .contains("MANDATORY DOUBLE SELF-ROAST")
        );
        let brief: DesignBrief =
            serde_json::from_str(include_str!("../../assetengine_core/examples/design-brief.json")).unwrap();
        e.commit_direction(p.id, brief).unwrap();
        let a=call(&mut e,"assetengine_asset_create",json!({"project_id":p.id,"name":"Selected draft","svg":include_str!("../../assetengine_core/examples/inventory-icon.svg")})).unwrap();
        assert_eq!(
            call(
                &mut e,
                "assetengine_asset_export",
                json!({"asset_id":a["asset"]["id"]})
            )
            .unwrap_err()
            .code(),
            "DESIGN_POLICY_REQUIRED"
        );
        let draft = call(
            &mut e,
            "assetengine_asset_preview",
            json!({"asset_id":a["asset"]["id"]}),
        )
        .unwrap();
        assert_eq!(draft["quality_state"], "DRAFT_NOT_APPROVED");
    }
}
