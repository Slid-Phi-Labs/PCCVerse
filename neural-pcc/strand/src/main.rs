//! `strand encode` and `strand decode` for JSONL agent events.
//!
//! Each input line is `{"ts":1,"kind":"user","name":"chat","body":"hello"}`.
//! Bytes that are not UTF-8 use `body_bytes` instead of `body`.

use std::env;
use std::fs;
use std::io::{self, Read, Write};
use std::process::ExitCode;

use serde::Deserialize;
use strand::{decode, encode, Event, Kind, Profile};

#[derive(Deserialize)]
struct InputEvent {
    ts: u64,
    kind: String,
    #[serde(default)]
    name: String,
    body: Option<String>,
    body_bytes: Option<Vec<u8>>,
}

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(message) => {
            eprintln!("strand: {message}");
            if message.starts_with("usage:") {
                ExitCode::from(2)
            } else {
                ExitCode::from(1)
            }
        }
    }
}

fn run() -> Result<(), String> {
    let args: Vec<String> = env::args().skip(1).collect();
    if args.is_empty() || args.iter().any(|arg| arg == "--help" || arg == "-h") {
        return Err(usage());
    }
    match args[0].as_str() {
        "encode" => encode_cmd(&args[1..]),
        "decode" => decode_cmd(&args[1..]),
        _ => Err(usage()),
    }
}

fn encode_cmd(args: &[String]) -> Result<(), String> {
    let mut profile = Profile::Balanced;
    let mut output = None;
    let mut input = None;
    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "--hot" => profile = Profile::Hot,
            "--balanced" => profile = Profile::Balanced,
            "--cold" => profile = Profile::Cold,
            "-o" => {
                i += 1;
                output = Some(args.get(i).ok_or("missing path after -o")?.clone());
            }
            other if other.starts_with('-') => return Err(format!("unknown flag {other}")),
            other => {
                if input.is_some() {
                    return Err("only one input file is accepted".to_string());
                }
                input = Some(other.to_string());
            }
        }
        i += 1;
    }
    let bytes = read_input(input.as_deref())?;
    let text = String::from_utf8(bytes).map_err(|_| "input is not UTF-8 JSONL".to_string())?;
    let mut events = Vec::new();
    for (line_no, line) in text.lines().enumerate() {
        if line.trim().is_empty() {
            continue;
        }
        let parsed: InputEvent = serde_json::from_str(line)
            .map_err(|err| format!("line {}: {err}", line_no + 1))?;
        let kind = Kind::parse(&parsed.kind)
            .ok_or_else(|| format!("line {}: unknown kind {}", line_no + 1, parsed.kind))?;
        let body = match (parsed.body_bytes, parsed.body) {
            (Some(bytes), _) => bytes,
            (None, Some(text)) => text.into_bytes(),
            (None, None) => Vec::new(),
        };
        events.push(Event {
            ts_us: parsed.ts,
            kind,
            name: parsed.name,
            body,
        });
    }
    let frame = encode(&events, profile).map_err(|err| err.to_string())?;
    write_output(output.as_deref(), &frame)
}

fn decode_cmd(args: &[String]) -> Result<(), String> {
    let mut output = None;
    let mut input = None;
    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "-o" => {
                i += 1;
                output = Some(args.get(i).ok_or("missing path after -o")?.clone());
            }
            other if other.starts_with('-') => return Err(format!("unknown flag {other}")),
            other => {
                if input.is_some() {
                    return Err("only one input file is accepted".to_string());
                }
                input = Some(other.to_string());
            }
        }
        i += 1;
    }
    let bytes = read_input(input.as_deref())?;
    let events = decode(&bytes).map_err(|err| err.to_string())?;
    let mut out = Vec::new();
    for event in events {
        let mut object = serde_json::json!({
            "ts": event.ts_us,
            "kind": event.kind.as_str(),
            "name": event.name,
        });
        match String::from_utf8(event.body) {
            Ok(text) => object["body"] = serde_json::Value::String(text),
            Err(err) => {
                object["body_bytes"] = serde_json::Value::Array(
                    err.into_bytes().into_iter().map(|b| serde_json::json!(b)).collect(),
                );
            }
        }
        out.extend(serde_json::to_vec(&object).map_err(|err| err.to_string())?);
        out.push(b'\n');
    }
    write_output(output.as_deref(), &out)
}

fn read_input(path: Option<&str>) -> Result<Vec<u8>, String> {
    match path {
        None | Some("-") => {
            let mut bytes = Vec::new();
            io::stdin().read_to_end(&mut bytes).map_err(|err| err.to_string())?;
            Ok(bytes)
        }
        Some(path) => fs::read(path).map_err(|err| format!("{path}: {err}")),
    }
}

fn write_output(path: Option<&str>, bytes: &[u8]) -> Result<(), String> {
    match path {
        None | Some("-") => {
            let mut stdout = io::stdout().lock();
            stdout.write_all(bytes).map_err(|err| err.to_string())
        }
        Some(path) => fs::write(path, bytes).map_err(|err| format!("{path}: {err}")),
    }
}

fn usage() -> String {
    "usage:\n  strand encode [--hot|--balanced|--cold] [-o file] [input.jsonl]\n  strand decode [-o file] [input.strand]\n\nDefault profile is --balanced. Omit the file, or pass -, to use stdin/stdout.".to_string()
}
