mod mcp;
mod runtime;
mod tools;

use assetengine_core::Engine;
use clap::{Parser, Subcommand};
use serde_json::{Value, json};
use std::path::PathBuf;

#[derive(Parser)]
#[command(version, about = "Headless, agent-native SVG asset foundation")]
struct Cli {
    /// Operator-selected local data root; MCP callers cannot change it.
    #[arg(long, default_value = ".assetengine")]
    root: PathBuf,
    #[command(subcommand)]
    command: Command,
}

#[derive(Subcommand)]
enum Command {
    /// Print the full mandatory universal design protocol without opening storage.
    DesignProtocol,
    /// Run the MCP 2025-11-25 stdio server.
    Mcp,
    /// List available versioned tool schemas as JSON.
    Tools,
    /// Invoke a service operation with JSON arguments (identical to MCP tools).
    Call {
        tool: String,
        #[arg(default_value = "{}")]
        arguments: String,
    },
    /// Run a local example. Use scripts/mcp_demo.py for an external MCP client.
    Demo,
    /// Drain queued jobs using supervised child processes, then exit.
    Work,
    /// Private operator-side worker entry; requires a matching active lease.
    #[command(hide = true)]
    InternalJobWorker {
        job_id: uuid::Uuid,
        token: uuid::Uuid,
    },
}

fn run(cli: Cli) -> Result<(), Box<dyn std::error::Error>> {
    if matches!(cli.command, Command::DesignProtocol) {
        println!("{}", assetengine_core::design::PROTOCOL);
        return Ok(());
    }
    let mut engine = Engine::open(&cli.root)?;
    let result = match cli.command {
        Command::DesignProtocol => unreachable!(),
        Command::Mcp => {
            let _runtime = runtime::Runtime::start(engine.root())?;
            mcp::serve(&mut engine)?;
            return Ok(());
        }
        Command::Work => {
            runtime::drain(engine.root())?;
            json!({"status":"drained"})
        }
        Command::InternalJobWorker { job_id, token } => {
            engine.execute_job(job_id, token)?;
            return Ok(());
        }
        Command::Tools => json!({"tools":tools::definitions()}),
        Command::Call { tool, arguments } => {
            tools::call(&mut engine, &tool, serde_json::from_str(&arguments)?)?
        }
        Command::Demo => demo(&mut engine)?,
    };
    println!("{}", serde_json::to_string_pretty(&result)?);
    Ok(())
}

fn demo(engine: &mut Engine) -> assetengine_core::Result<Value> {
    let project = engine.create_project("Inventory icon demo")?;
    let source = include_str!("../../assetengine_core/examples/inventory-icon.svg");
    let asset = engine.create_asset(project.id, "Crystal inventory icon", source)?;
    let preview = engine.render(asset.id, None)?;
    let original = engine.validate(asset.id, None)?;
    let revision = engine.modify(
        asset.id,
        asset.head,
        &source.replace("#62e8ff", "#a2ffcb"),
        "Adjust crystal highlight",
    )?;
    Ok(
        json!({"quality_state":"DRAFT_NOT_APPROVED","project":project,"asset":asset,"original_preview":preview,
        "original_validation":original,"comparison":engine.compare(asset.id,asset.head,revision.id)?,
        "validation":engine.validate(asset.id,None)?,"artifacts":engine.export_draft(asset.id,None)?}),
    )
}

fn main() {
    if let Err(error) = run(Cli::parse()) {
        eprintln!("{}", json!({"error":error.to_string()}));
        std::process::exit(1);
    }
}
