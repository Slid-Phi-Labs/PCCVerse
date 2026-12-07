//! Round-trip tests for the public strand API (betterment lab-x44 pass 26).
use strand::{decode, encode, Event, Kind, Profile};

fn sample_events() -> Vec<Event> {
    vec![
        Event {
            ts_us: 1_700_000_000_000_000,
            kind: Kind::System,
            name: "boot".into(),
            body: b"system prompt: be exact, refuse rather than guess".to_vec(),
        },
        Event {
            ts_us: 1_700_000_000_001_000,
            kind: Kind::User,
            name: "ask".into(),
            body: b"system prompt: be exact, refuse rather than guess".to_vec(),
        },
        Event {
            ts_us: 1_700_000_000_002_000,
            kind: Kind::Blob,
            name: "noise".into(),
            body: (0u32..4096).map(|i| (i.wrapping_mul(2654435761) >> 24) as u8).collect(),
        },
        Event {
            ts_us: 1_700_000_000_003_000,
            kind: Kind::ToolResult,
            name: "empty".into(),
            body: Vec::new(),
        },
    ]
}

#[test]
fn round_trip_all_profiles() {
    let events = sample_events();
    for profile in [Profile::Hot, Profile::Balanced, Profile::Cold] {
        let frame = encode(&events, profile).expect("encode");
        assert!(frame.starts_with(b"STRD"), "frame magic");
        let back = decode(&frame).expect("decode");
        assert_eq!(back, events, "profile {profile:?} must round-trip exactly");
    }
}

#[test]
fn kind_names_round_trip() {
    for kind in [
        Kind::System,
        Kind::User,
        Kind::Assistant,
        Kind::ToolCall,
        Kind::ToolResult,
        Kind::File,
        Kind::Blob,
    ] {
        assert_eq!(Kind::parse(kind.as_str()), Some(kind));
    }
    assert_eq!(Kind::parse("nonsense"), None);
}

#[test]
fn corrupt_frame_is_refused() {
    assert!(decode(b"not a strand frame").is_err());
    assert!(decode(&[]).is_err());
}
