//! Measure Strand against LZ4 and zstd on a repetitive agent session.

use std::time::Instant;

use strand::{decode, decode_view, encode_view, encode_with_stats, Event, Kind, Piece, Profile};

fn main() {
    let (events, prompt_index) = sample_session();
    let json = to_jsonl(&events);
    println!("session events: {}", events.len());
    println!("jsonl bytes:    {}", json.len());
    println!("body bytes:     {}", events.iter().map(|e| e.body.len()).sum::<usize>());
    println!();
    println!(
        "{:<22} {:>12} {:>8} {:>12} {:>12}",
        "method", "bytes", "ratio", "encode MB/s", "decode MB/s"
    );

    report("lz4 jsonl", &json, |bytes| {
        lz4_flex::decompress_size_prepended(bytes).map(|plain| plain == json).unwrap_or(false)
    });
    report("zstd-3 jsonl", &json, |bytes| {
        zstd::stream::decode_all(&bytes[4..]).map(|plain| plain == json).unwrap_or(false)
    });
    report("zstd-19 jsonl", &json, |bytes| {
        zstd::stream::decode_all(&bytes[4..]).map(|plain| plain == json).unwrap_or(false)
    });

    for (name, profile) in [
        ("strand hot", Profile::Hot),
        ("strand balanced", Profile::Balanced),
        ("strand cold", Profile::Cold),
    ] {
        let start = Instant::now();
        let (encoded, stats) = encode_with_stats(&events, profile).expect("encode");
        let encode_s = start.elapsed().as_secs_f64();
        let start = Instant::now();
        let decoded = decode(&encoded).expect("decode");
        let decode_s = start.elapsed().as_secs_f64();
        assert_eq!(decoded, events);
        print_row(name, json.len(), encoded.len(), encode_s, decode_s);
        println!(
            "    exact {}  slices {}  chunk copies {}  symbols {}  side {}",
            stats.exact, stats.slices, stats.chunk_copies, stats.symbols, stats.side_bytes
        );
    }

    let context = render_context(&events, prompt_index);
    let context_zstd = zstd_at(&context, 3);
    let pieces = context_pieces(&events, prompt_index);
    let view = encode_view(&events, &pieces).expect("view");
    let rebuilt = decode_view(&events, &view).expect("rebuild");
    assert_eq!(rebuilt, context);
    println!();
    println!("next context, raw:         {} bytes", context.len());
    println!("next context, zstd-3:      {} bytes", context_zstd.len());
    println!("next context, strand view: {} bytes", view.len());
}

fn report(name: &str, json: &[u8], check: impl Fn(&[u8]) -> bool) {
    let start = Instant::now();
    let encoded = match name {
        "lz4 jsonl" => lz4_flex::compress_prepend_size(json),
        "zstd-3 jsonl" => zstd_at(json, 3),
        "zstd-19 jsonl" => zstd_at(json, 19),
        _ => unreachable!(),
    };
    let encode_s = start.elapsed().as_secs_f64();
    let start = Instant::now();
    assert!(check(&encoded), "{name} did not round-trip");
    let decode_s = start.elapsed().as_secs_f64();
    print_row(name, json.len(), encoded.len(), encode_s, decode_s);
}

fn print_row(name: &str, input: usize, encoded: usize, encode_s: f64, decode_s: f64) {
    let ratio = input as f64 / encoded as f64;
    let mb = input as f64 / 1_000_000.0;
    println!(
        "{:<22} {:>12} {:>7.2}x {:>12.1} {:>12.1}",
        name,
        encoded,
        ratio,
        mb / encode_s.max(1e-9),
        mb / decode_s.max(1e-9)
    );
}

fn zstd_at(data: &[u8], level: i32) -> Vec<u8> {
    let mut out = Vec::new();
    out.extend_from_slice(&(data.len() as u32).to_le_bytes());
    out.extend(zstd::stream::encode_all(data, level).expect("zstd"));
    out
}

fn sample_session() -> (Vec<Event>, usize) {
    let prompt = format!(
        "You are the repository agent. Follow the tool schema exactly. \
         Never invent file contents. The workspace root is C:/src/app. \
         Tools: read_file(path), write_file(path, contents), run_tests(filter). \
         {}",
        "Policy text. ".repeat(400)
    );
    let schema = format!(
        "{{\"name\":\"read_file\",\"parameters\":{{\"path\":{{\"type\":\"string\"}}}}}}{}",
        " ".repeat(1500)
    );
    let mut file = Vec::new();
    for i in 0..60_000 {
        file.push(b"fn step() { return prior + 1; }\n"[i % 32]);
    }
    let mut edited = file.clone();
    edited[24_000..25_000].fill(b'Z');

    let mut blob = vec![0u8; 80_000];
    let mut state = 0xA5A5_1234u32;
    for byte in &mut blob {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        *byte = (state >> 4) as u8;
    }

    let mut events = Vec::new();
    events.push(ev(1, Kind::System, "prompt", prompt.as_bytes()));
    let prompt_index = 0;
    events.push(ev(2, Kind::System, "schema", schema.as_bytes()));
    events.push(ev(3, Kind::File, "src/lib.rs", &file));
    let mut repeated_result = None;
    for turn in 0..80 {
        let ts = 1_000 + turn * 25;
        events.push(ev(ts, Kind::System, "prompt", prompt.as_bytes()));
        events.push(ev(ts + 1, Kind::System, "schema", schema.as_bytes()));
        events.push(ev(
            ts + 2,
            Kind::User,
            "user",
            format!("Turn {turn}: update the parser and show the diff.").as_bytes(),
        ));
        events.push(ev(
            ts + 3,
            Kind::Assistant,
            "assistant",
            format!(
                "I will read src/lib.rs, change the match arm for turn {turn}, and run the tests."
            )
            .as_bytes(),
        ));
        events.push(ev(
            ts + 4,
            Kind::ToolCall,
            "read_file",
            format!("{{\"path\":\"src/lib.rs\",\"turn\":{turn}}}").as_bytes(),
        ));
        let result = if turn % 4 == 0 {
            format!("error: unused import on line {turn}\n{}", "note: ".repeat(80))
        } else {
            repeated_result
                .get_or_insert_with(|| format!("ok\n{}", "passed auth::login\n".repeat(60)))
                .clone()
        };
        events.push(ev(ts + 5, Kind::ToolResult, "read_file", result.as_bytes()));
    }
    events.push(ev(9_000, Kind::File, "src/lib.rs", &edited));
    events.push(ev(9_001, Kind::Blob, "screenshot", &blob));
    (events, prompt_index)
}

fn context_pieces(events: &[Event], prompt_index: usize) -> Vec<Piece> {
    let mut pieces = vec![
        Piece::Borrow { event: prompt_index, start: 0, len: events[prompt_index].body.len() },
        Piece::Borrow { event: 1, start: 0, len: events[1].body.len() },
    ];
    let start = events.len().saturating_sub(8);
    for index in start..events.len() {
        if events[index].kind == Kind::Blob {
            continue;
        }
        pieces.push(Piece::Borrow { event: index, start: 0, len: events[index].body.len() });
    }
    pieces.push(Piece::Novel(b"User: ship the encoder.".to_vec()));
    pieces
}

fn render_context(events: &[Event], prompt_index: usize) -> Vec<u8> {
    let pieces = context_pieces(events, prompt_index);
    let mut out = Vec::new();
    for piece in pieces {
        match piece {
            Piece::Borrow { event, start, len } => {
                out.extend_from_slice(&events[event].body[start..start + len]);
            }
            Piece::Novel(bytes) => out.extend(bytes),
        }
    }
    out
}

fn ev(ts: u64, kind: Kind, name: &str, body: &[u8]) -> Event {
    Event { ts_us: ts, kind, name: name.to_string(), body: body.to_vec() }
}

fn to_jsonl(events: &[Event]) -> Vec<u8> {
    let mut out = Vec::new();
    for event in events {
        out.extend_from_slice(br#"{"ts":"#);
        out.extend_from_slice(event.ts_us.to_string().as_bytes());
        out.extend_from_slice(br#","kind":""#);
        out.extend_from_slice(event.kind.as_str().as_bytes());
        out.extend_from_slice(br#"","name":""#);
        push_escaped(&mut out, event.name.as_bytes());
        out.extend_from_slice(br#"","body":""#);
        push_escaped(&mut out, &event.body);
        out.extend_from_slice(b"\"}\n");
    }
    out
}

fn push_escaped(out: &mut Vec<u8>, bytes: &[u8]) {
    for &byte in bytes {
        match byte {
            b'"' => out.extend_from_slice(br#"\""#),
            b'\\' => out.extend_from_slice(br#"\\"#),
            b'\n' => out.extend_from_slice(br#"\n"#),
            0x20..=0x7e => out.push(byte),
            _ => {
                out.extend_from_slice(format!("\\u{:04x}", byte).as_bytes());
            }
        }
    }
}
