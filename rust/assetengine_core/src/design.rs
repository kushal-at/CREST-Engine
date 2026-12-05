//! Universal design protocol plus evidence gates. Human/agent judgment remains attributed.
use crate::{Artifact, Engine, Error, Result, digest};
use rusqlite::{OptionalExtension, params};
use serde::{Deserialize, Serialize};
use uuid::Uuid;
pub const PROTOCOL: &str = include_str!("../policies/UNSLOP.md");
pub const GATES: &[&str] = &[
    "logo_replacement",
    "gradient_removal",
    "typography_only",
    "asset_authenticity",
    "screenshot",
    "usability",
    "realism",
    "originality",
    "restraint",
    "context",
    "accessibility",
    "craftsmanship",
    "honesty",
    "professional_comparison",
];

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Candidate {
    pub id: String,
    pub concept: String,
    pub suitability: String,
    pub weakness: String,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Reference {
    pub source: String,
    pub finding: String,
    pub usage_rights: String,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct DesignBrief {
    pub purpose: String,
    pub audience: String,
    pub context: String,
    pub constraints: Vec<String>,
    pub assumptions: Vec<String>,
    /// Public concise critique findings, not private reasoning transcripts.
    pub default_critique: Vec<String>,
    pub alternative_critique: Vec<String>,
    pub references: Vec<Reference>,
    pub research_limitations: Vec<String>,
    pub asset_strategy: String,
    pub directions: Vec<Candidate>,
    pub selected_direction: String,
    pub selection_reason: String,
    pub palette_reason: String,
    pub typography_reason: String,
    pub composition: String,
    pub signature: String,
    pub technique_justifications: Vec<String>,
    pub generator_fit: String,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Direction {
    pub id: Uuid,
    pub project_id: Uuid,
    pub protocol_hash: String,
    pub brief: DesignBrief,
}
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Verdict {
    Pass,
    Fail,
    NotEvaluated,
    NotApplicable,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct GateFinding {
    pub gate: String,
    pub verdict: Verdict,
    pub evidence: String,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ReviewInput {
    pub direction_id: Uuid,
    pub preview: Artifact,
    pub reviewer: String,
    pub inspection: String,
    pub findings: Vec<GateFinding>,
    pub corrections: Vec<String>,
    pub unresolved: Vec<String>,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DesignReview {
    pub asset_id: Uuid,
    pub revision_id: Uuid,
    pub input: ReviewInput,
    pub eligible: bool,
    pub judgment: String,
}

fn problem(s: &str) -> Error {
    Error::DesignPolicy(s.into())
}
fn meaningful(s: &str) -> bool {
    s.trim().len() >= 8 && s.len() <= 16_384
}
fn brief_valid(b: &DesignBrief) -> Result<()> {
    for value in [
        &b.purpose,
        &b.audience,
        &b.context,
        &b.asset_strategy,
        &b.selection_reason,
        &b.palette_reason,
        &b.typography_reason,
        &b.composition,
        &b.signature,
        &b.generator_fit,
    ] {
        if !meaningful(value) {
            return Err(problem(
                "brief fields need concrete explanations (8..16384 bytes)",
            ));
        }
    }
    for (name, list, min) in [
        ("default critique", &b.default_critique, 5),
        ("alternative critique", &b.alternative_critique, 1),
        ("constraints", &b.constraints, 1),
    ] {
        if list.len() < min || list.iter().any(|s| !meaningful(s)) {
            return Err(problem(&format!(
                "{name} needs at least {min} concrete findings"
            )));
        }
    }
    if b.directions.len() < 3 || b.directions.len() > 12 {
        return Err(problem(
            "consider at least three conceptually distinct directions; maximum twelve",
        ));
    }
    let mut ids = std::collections::BTreeSet::new();
    let mut concepts = std::collections::BTreeSet::new();
    for c in &b.directions {
        if c.id.is_empty()
            || !ids.insert(&c.id)
            || !concepts.insert(c.concept.trim().to_lowercase())
            || ![&c.concept, &c.suitability, &c.weakness]
                .iter()
                .all(|s| meaningful(s))
        {
            return Err(problem(
                "direction IDs/concepts must be distinct with suitability and weaknesses",
            ));
        }
    }
    if !ids.contains(&b.selected_direction) {
        return Err(problem(
            "selected_direction must identify exactly one considered direction",
        ));
    }
    if b.references.is_empty() && b.research_limitations.iter().all(|s| !meaningful(s)) {
        return Err(problem(
            "provide researched references or disclose concrete research limitations",
        ));
    }
    for r in &b.references {
        if ![&r.source, &r.finding, &r.usage_rights]
            .iter()
            .all(|s| meaningful(s))
        {
            return Err(problem(
                "references require a source, relevant finding and reuse/license disposition",
            ));
        }
    }
    Ok(())
}
impl Engine {
    pub fn commit_direction(&mut self, project: Uuid, brief: DesignBrief) -> Result<Direction> {
        self.project(project)?;
        brief_valid(&brief)?;
        let direction = Direction {
            id: Uuid::new_v4(),
            project_id: project,
            protocol_hash: digest(PROTOCOL.as_bytes()),
            brief,
        };
        self.db.execute("INSERT INTO design_directions VALUES(?1,?2,?3) ON CONFLICT(project) DO UPDATE SET id=excluded.id,data=excluded.data",params![project.to_string(),direction.id.to_string(),serde_json::to_string(&direction)?])?;
        Ok(direction)
    }
    pub fn design_direction(&self, project: Uuid) -> Result<Direction> {
        self.project(project)?;
        let data: Option<String> = self
            .db
            .query_row(
                "SELECT data FROM design_directions WHERE project=?1",
                [project.to_string()],
                |r| r.get(0),
            )
            .optional()?;
        let direction:Direction=serde_json::from_str(&data.ok_or_else(||problem("read design_protocol, then commit a context-specific design direction before generation"))?)?;
        if direction.protocol_hash != digest(PROTOCOL.as_bytes()) {
            return Err(problem(
                "protocol changed; recommit the direction and review",
            ));
        }
        Ok(direction)
    }
    pub fn record_design_review(
        &mut self,
        asset: Uuid,
        revision: Option<Uuid>,
        input: ReviewInput,
    ) -> Result<DesignReview> {
        let tx = self
            .db
            .transaction_with_behavior(rusqlite::TransactionBehavior::Immediate)?;
        // Transaction prevents a competing project-direction replacement during review registration.
        let row: (String, String) = tx.query_row(
            "SELECT project,head FROM assets WHERE id=?1",
            [asset.to_string()],
            |r| Ok((r.get(0)?, r.get(1)?)),
        )?;
        let revision = revision
            .unwrap_or(Uuid::parse_str(&row.1).map_err(|_| problem("invalid stored head"))?);
        let owner: bool = tx.query_row(
            "SELECT EXISTS(SELECT 1 FROM revisions WHERE id=?1 AND asset=?2)",
            params![revision.to_string(), asset.to_string()],
            |r| r.get(0),
        )?;
        if !owner {
            return Err(problem("revision does not belong to asset"));
        }
        let direction: Option<String> = tx
            .query_row(
                "SELECT data FROM design_directions WHERE project=?1",
                [row.0],
                |r| r.get(0),
            )
            .optional()?;
        let direction: Direction =
            serde_json::from_str(&direction.ok_or_else(|| problem("commit a direction first"))?)?;
        if direction.id != input.direction_id
            || direction.protocol_hash != digest(PROTOCOL.as_bytes())
        {
            return Err(problem("review direction is stale"));
        }
        if !meaningful(&input.reviewer) || !meaningful(&input.inspection) {
            return Err(problem(
                "review needs attributed reviewer and concrete visual inspection summary",
            ));
        }
        let evidence: Option<(String, String, String)> = tx
            .query_row(
                "SELECT revision,hash,media FROM design_evidence WHERE path=?1",
                [&input.preview.path],
                |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?)),
            )
            .optional()?;
        let evidence = evidence.ok_or_else(|| {
            problem("preview must be an artifact actually rendered by this engine")
        })?;
        if evidence.0 != revision.to_string()
            || input.preview.revision_id != revision
            || input.preview.media_type != "image/png"
            || evidence.2 != "image/png"
            || evidence.1 != input.preview.sha256
            || digest(&std::fs::read(&input.preview.path)?) != evidence.1
        {
            return Err(problem(
                "preview revision/hash does not match rendered evidence",
            ));
        }
        let mut gates = std::collections::BTreeSet::new();
        for f in &input.findings {
            if !GATES.contains(&f.gate.as_str())
                || !gates.insert(f.gate.as_str())
                || !meaningful(&f.evidence)
            {
                return Err(problem(
                    "quality gates require distinct known IDs and concrete evidence or N/A justification",
                ));
            }
        }
        if gates.len() != GATES.len() {
            return Err(problem("review all fourteen UNSLOP final quality gates"));
        }
        for gate in ["screenshot", "context", "honesty"] {
            if input
                .findings
                .iter()
                .any(|f| f.gate == gate && f.verdict == Verdict::NotApplicable)
            {
                return Err(problem(
                    "screenshot, context and honesty gates cannot be waived",
                ));
            }
        }
        let kind: Option<String> = tx
            .query_row(
                "SELECT kind FROM asset_kinds WHERE asset=?1",
                [asset.to_string()],
                |r| r.get(0),
            )
            .optional()?;
        let source: String = tx.query_row(
            "SELECT s.svg FROM revisions r JOIN sources s ON s.hash=r.hash WHERE r.id=?1",
            [revision.to_string()],
            |r| r.get(0),
        )?;
        match kind.as_deref().unwrap_or("svg") {
            "svg" => {
                if crate::validate(&source).status != "PASS" {
                    return Err(problem("deterministic SVG validation failed"));
                }
            }
            "scene" => crate::scene::validate_scene(&serde_json::from_str(&source)?)?,
            "combat_replay" => crate::combat::validate_replay(&serde_json::from_str(&source)?)?,
            _ => {
                return Err(problem(
                    "no deterministic validator available for asset type",
                ));
            }
        }
        let eligible = input.unresolved.is_empty()
            && input
                .findings
                .iter()
                .all(|f| matches!(f.verdict, Verdict::Pass | Verdict::NotApplicable));
        let review=DesignReview{asset_id:asset,revision_id:revision,input,eligible,judgment:"Reviewer-supplied subjective assessment; evidence completeness is checked, artistic truth is not certified".into()};
        tx.execute("INSERT INTO design_reviews VALUES(?1,?2,?3,?4) ON CONFLICT(asset,revision,direction) DO UPDATE SET data=excluded.data",params![asset.to_string(),revision.to_string(),direction.id.to_string(),serde_json::to_string(&review)?])?;
        tx.commit()?;
        Ok(review)
    }
    pub fn require_design_review(
        &self,
        asset: Uuid,
        revision: Option<Uuid>,
    ) -> Result<DesignReview> {
        let a = self.asset(asset)?;
        let rev = self.load_revision(asset, revision)?;
        let d = self.design_direction(a.project_id)?;
        let data: Option<String> = self
            .db
            .query_row(
                "SELECT data FROM design_reviews WHERE asset=?1 AND revision=?2 AND direction=?3",
                params![asset.to_string(), rev.id.to_string(), d.id.to_string()],
                |r| r.get(0),
            )
            .optional()?;
        let review:DesignReview=serde_json::from_str(&data.ok_or_else(||problem("render/inspect this revision and record a complete design_review before final export"))?)?;
        if !review.eligible {
            return Err(problem(
                "failed, unexecuted or unresolved quality gates block final export",
            ));
        }
        if digest(&std::fs::read(&review.input.preview.path)?) != review.input.preview.sha256 {
            return Err(problem(
                "inspection preview changed or is missing; inspect and review again",
            ));
        }
        Ok(review)
    }
}

pub fn brief_schema() -> serde_json::Value {
    use serde_json::json;
    let text = json!({"type":"string","minLength":8,"maxLength":16384});
    let list = json!({"type":"array","items":text,"maxItems":64});
    let mut props = serde_json::Map::new();
    for key in [
        "purpose",
        "audience",
        "context",
        "asset_strategy",
        "selection_reason",
        "palette_reason",
        "typography_reason",
        "composition",
        "signature",
        "generator_fit",
    ] {
        props.insert(key.into(), text.clone());
    }
    for key in [
        "constraints",
        "assumptions",
        "default_critique",
        "alternative_critique",
        "research_limitations",
        "technique_justifications",
    ] {
        props.insert(key.into(), list.clone());
    }
    props.insert(
        "selected_direction".into(),
        json!({"type":"string","minLength":1}),
    );
    props.insert("directions".into(),json!({"type":"array","minItems":3,"maxItems":12,"items":{"type":"object","additionalProperties":false,"required":["id","concept","suitability","weakness"],"properties":{"id":{"type":"string"},"concept":text,"suitability":text,"weakness":text}}}));
    props.insert("references".into(),json!({"type":"array","maxItems":64,"items":{"type":"object","additionalProperties":false,"required":["source","finding","usage_rights"],"properties":{"source":text,"finding":text,"usage_rights":text}}}));
    let required: Vec<_> = props.keys().cloned().collect();
    json!({"type":"object","additionalProperties":false,"properties":props,"required":required})
}

pub fn review_schema() -> serde_json::Value {
    use serde_json::json;
    let id = json!({"type":"string","format":"uuid"});
    let text = json!({"type":"string","minLength":8,"maxLength":16384});
    json!({"type":"object","additionalProperties":false,"required":["direction_id","preview","reviewer","inspection","findings","corrections","unresolved"],"properties":{
        "direction_id":id,"preview":{"type":"object","required":["revision_id","path","media_type","sha256","bytes"],"properties":{"revision_id":id,"path":{"type":"string"},"media_type":{"const":"image/png"},"sha256":{"type":"string"},"bytes":{"type":"integer"}}},
        "reviewer":text,"inspection":text,"findings":{"type":"array","minItems":14,"maxItems":14,"items":{"type":"object","additionalProperties":false,"required":["gate","verdict","evidence"],"properties":{"gate":{"enum":GATES},"verdict":{"enum":["pass","fail","not_evaluated","not_applicable"]},"evidence":text}}},"corrections":{"type":"array","items":text},"unresolved":{"type":"array","items":text}}})
}
