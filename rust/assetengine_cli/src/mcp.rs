use crate::tools;
use assetengine_core::Engine;
use serde_json::{Value, json};
use std::io::{self, BufRead, Write};

const MAX_MESSAGE: usize = 2 * 1024 * 1024;
const VERSION: &str = "2025-11-25";

pub fn serve(engine: &mut Engine) -> io::Result<()> {
    let stdin = io::stdin();
    let mut input = stdin.lock();
    let mut output = io::stdout().lock();
    let mut session = Session::default();
    loop {
        let mut bytes = Vec::new();
        // Read at most MAX_MESSAGE + 1 without allocating an arbitrary input line.
        loop {
            let buf = input.fill_buf()?;
            if buf.is_empty() {
                break;
            }
            let take = buf
                .iter()
                .position(|b| *b == b'\n')
                .map_or(buf.len(), |i| i + 1);
            if bytes.len() + take > MAX_MESSAGE {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidData,
                    "MCP message exceeds 2 MiB",
                ));
            }
            bytes.extend_from_slice(&buf[..take]);
            input.consume(take);
            if bytes.last() == Some(&b'\n') {
                break;
            }
        }
        if bytes.is_empty() {
            break;
        }
        let response = match serde_json::from_slice::<Value>(&bytes) {
            Ok(value) => session.handle(engine, value),
            Err(_) => Some(error(Value::Null, -32700, "Parse error")),
        };
        if let Some(response) = response {
            serde_json::to_writer(&mut output, &response)?;
            output.write_all(b"\n")?;
            output.flush()?;
        }
    }
    Ok(())
}

#[derive(Default)]
struct Session {
    initialized: bool,
    ready: bool,
}

impl Session {
    fn handle(&mut self, engine: &mut Engine, request: Value) -> Option<Value> {
        let id = request.get("id").cloned();
        let method = request.get("method").and_then(Value::as_str);
        if !request.is_object()
            || request["jsonrpc"] != "2.0"
            || method.is_none()
            || id
                .as_ref()
                .is_some_and(|v| !v.is_string() && !v.is_number())
        {
            return Some(error(Value::Null, -32600, "Invalid Request"));
        }
        let method = method.unwrap_or_default();
        if id.is_none() {
            if method == "notifications/initialized" && self.initialized {
                self.ready = true;
            }
            return None;
        }
        let id = id.unwrap_or_default();
        if method == "ping" {
            return Some(json!({"jsonrpc":"2.0","id":id,"result":{}}));
        }
        let result = match method {
            "initialize" => {
                if self.initialized {
                    return Some(error(id, -32600, "Already initialized"));
                }
                let params = &request["params"];
                if !params["protocolVersion"].is_string()
                    || !params["capabilities"].is_object()
                    || !params["clientInfo"]["name"].is_string()
                    || !params["clientInfo"]["version"].is_string()
                {
                    return Some(error(id, -32602, "Invalid initialize parameters"));
                }
                self.initialized = true;
                json!({"protocolVersion":VERSION,"capabilities":{"tools":{"listChanged":false}},
                    "serverInfo":{"name":"assetengine","version":env!("CARGO_PKG_VERSION")},
                    "instructions":"UNSLOP is mandatory across all styles. First read assetengine_design_protocol. Commit project context, two concise critiques and three distinct directions with one justified selection using design_commit before generation. Render/inspect drafts, record fourteen revision-specific quality gates with design_review, then final-export. Use asset_preview or render/preview jobs for unapproved inspection only. Never fabricate research or visual inspection; disclose missing tools. Aesthetic techniques are contextual, not banned. Built-in generators have fixed styles: assess suitability, or author custom SVG. Reviewer scores/claims are subjective, not verified artistic truth. No AI inference provider is included."})
            }
            _ if !self.ready => {
                return Some(error(
                    id,
                    -32600,
                    "Initialize and send notifications/initialized first",
                ));
            }
            "tools/list" => {
                if request["params"].get("cursor").is_some() {
                    return Some(error(id, -32602, "No pagination cursor is supported"));
                }
                json!({"tools":tools::definitions()})
            }
            "tools/call" => {
                let Some(name) = request["params"]["name"].as_str() else {
                    return Some(error(id, -32602, "Missing tool name"));
                };
                if !tools::definitions().iter().any(|t| t["name"] == name) {
                    return Some(error(id, -32602, "Unknown tool"));
                }
                let arguments = request["params"]
                    .get("arguments")
                    .cloned()
                    .unwrap_or(json!({}));
                if !arguments.is_object() {
                    return Some(error(id, -32602, "arguments must be an object"));
                }
                match tools::call(engine, name, arguments) {
                    Ok(value) => {
                        json!({"content":[{"type":"text","text":value.to_string()}],"structuredContent":value,"isError":false})
                    }
                    Err(e) => {
                        json!({"content":[{"type":"text","text":json!({"code":e.code(),"message":e.to_string()}).to_string()}],"isError":true})
                    }
                }
            }
            _ => return Some(error(id, -32601, "Method not found")),
        };
        Some(json!({"jsonrpc":"2.0","id":id,"result":result}))
    }
}

fn error(id: Value, code: i32, message: &str) -> Value {
    json!({"jsonrpc":"2.0","id":id,"error":{"code":code,"message":message}})
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn lifecycle_and_errors() {
        let root = std::env::temp_dir().join(uuid::Uuid::new_v4().to_string());
        let mut engine = Engine::open(&root).unwrap();
        let mut session = Session::default();
        let list = json!({"jsonrpc":"2.0","id":1,"method":"tools/list"});
        assert_eq!(
            session.handle(&mut engine, list.clone()).unwrap()["error"]["code"],
            -32600
        );
        let init = json!({"jsonrpc":"2.0","id":2,"method":"initialize","params":{"protocolVersion":VERSION,"capabilities":{},"clientInfo":{"name":"test","version":"1"}}});
        assert_eq!(
            session.handle(&mut engine, init).unwrap()["result"]["protocolVersion"],
            VERSION
        );
        assert!(
            session
                .handle(
                    &mut engine,
                    json!({"jsonrpc":"2.0","method":"notifications/initialized"})
                )
                .is_none()
        );
        assert_eq!(
            session.handle(&mut engine, list).unwrap()["result"]["tools"]
                .as_array()
                .unwrap()
                .len(),
            35
        );
        assert_eq!(
            session.handle(&mut engine, json!([])).unwrap()["error"]["code"],
            -32600
        );
        drop(engine);
        std::fs::remove_dir_all(root).unwrap();
    }
}
