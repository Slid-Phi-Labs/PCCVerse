//! Run Strand on the Silesia corpus, one file at a time, and compare with LZ4 and zstd.
//!
//! Each file is one Strand event. That is the same method as the agent codec:
//! references, symbol coding, the entropy bypass, then LZ4 or zstd.

use std::env;
use std::fs;
use std::path::PathBuf;
use std::time::Instant;

use strand::{decode, encode_with_stats, Event, Kind, Profile};

#[derive(Clone, Copy)]
struct Score {
    bytes: u64,
    encode_s: f64,
    decode_s: f64,
}

fn main() {
    let dir = env::args().nth(1).unwrap_or_else(|| {
        r"C:\Users\ptasz\.acn\bench2\silesia".to_string()
    });
    let mut paths: Vec<PathBuf> = fs::read_dir(&dir)
        .unwrap_or_else(|err| panic!("cannot read {dir}: {err}"))
        .map(|entry| entry.expect("dir entry").path())
        .filter(|path| path.is_file())
        .collect();
    paths.sort();

    println!("corpus: {dir}");
    println!("files:  {}", paths.len());
    println!();
    println!(
        "{:<10} {:>12} {:>10} {:>10} {:>10} {:>10} {:>10} {:>10}",
        "file", "raw", "lz4", "zstd-3", "zstd-19", "hot", "balanced", "cold"
    );

    let mut raw = 0u64;
    let mut totals = [Score::default(); 6];
    for path in &paths {
        let name = path.file_name().and_then(|s| s.to_str()).unwrap_or("?");
        let data = fs::read(path).unwrap_or_else(|err| panic!("read {name}: {err}"));
        raw += data.len() as u64;

        let lz4 = time_lz4(&data);
        let z3 = time_zstd(&data, 3);
        let z19 = time_zstd(&data, 19);
        let hot = time_strand(&data, name, Profile::Hot);
        let balanced = time_strand(&data, name, Profile::Balanced);
        let cold = time_strand(&data, name, Profile::Cold);
        let scores = [lz4, z3, z19, hot, balanced, cold];
        for (total, score) in totals.iter_mut().zip(scores.iter()) {
            total.bytes += score.bytes;
            total.encode_s += score.encode_s;
            total.decode_s += score.decode_s;
        }
        println!(
            "{:<10} {:>12} {:>10} {:>10} {:>10} {:>10} {:>10} {:>10}",
            name,
            data.len(),
            scores[0].bytes,
            scores[1].bytes,
            scores[2].bytes,
            scores[3].bytes,
            scores[4].bytes,
            scores[5].bytes
        );
    }

    println!();
    println!(
        "{:<10} {:>12} {:>10} {:>10} {:>10} {:>10} {:>10} {:>10}",
        "TOTAL",
        raw,
        totals[0].bytes,
        totals[1].bytes,
        totals[2].bytes,
        totals[3].bytes,
        totals[4].bytes,
        totals[5].bytes
    );
    println!(
        "{:<10} {:>12} {:>9.2}x {:>9.2}x {:>9.2}x {:>9.2}x {:>9.2}x {:>9.2}x",
        "ratio",
        "",
        ratio(raw, totals[0].bytes),
        ratio(raw, totals[1].bytes),
        ratio(raw, totals[2].bytes),
        ratio(raw, totals[3].bytes),
        ratio(raw, totals[4].bytes),
        ratio(raw, totals[5].bytes)
    );
    println!();
    println!(
        "{:<12} {:>14} {:>14}",
        "method", "encode MB/s", "decode MB/s"
    );
    for (name, score) in ["lz4", "zstd-3", "zstd-19", "strand hot", "strand balanced", "strand cold"]
        .iter()
        .zip(totals.iter())
    {
        let mb = raw as f64 / 1_000_000.0;
        println!(
            "{:<12} {:>14.1} {:>14.1}",
            name,
            mb / score.encode_s.max(1e-9),
            mb / score.decode_s.max(1e-9)
        );
    }
}

impl Default for Score {
    fn default() -> Score {
        Score { bytes: 0, encode_s: 0.0, decode_s: 0.0 }
    }
}

fn ratio(raw: u64, encoded: u64) -> f64 {
    raw as f64 / encoded.max(1) as f64
}

fn time_lz4(data: &[u8]) -> Score {
    let start = Instant::now();
    let encoded = lz4_flex::compress_prepend_size(data);
    let encode_s = start.elapsed().as_secs_f64();
    let start = Instant::now();
    let decoded = lz4_flex::decompress_size_prepended(&encoded).expect("lz4 decode");
    let decode_s = start.elapsed().as_secs_f64();
    assert_eq!(decoded, data);
    Score { bytes: encoded.len() as u64, encode_s, decode_s }
}

fn time_zstd(data: &[u8], level: i32) -> Score {
    let start = Instant::now();
    let encoded = zstd::stream::encode_all(data, level).expect("zstd encode");
    let encode_s = start.elapsed().as_secs_f64();
    let start = Instant::now();
    let decoded = zstd::stream::decode_all(encoded.as_slice()).expect("zstd decode");
    let decode_s = start.elapsed().as_secs_f64();
    assert_eq!(decoded, data);
    Score { bytes: encoded.len() as u64, encode_s, decode_s }
}

fn time_strand(data: &[u8], name: &str, profile: Profile) -> Score {
    let event = Event {
        ts_us: 0,
        kind: Kind::File,
        name: name.to_string(),
        body: data.to_vec(),
    };
    let start = Instant::now();
    let (encoded, _stats) = encode_with_stats(std::slice::from_ref(&event), profile).expect("strand encode");
    let encode_s = start.elapsed().as_secs_f64();
    let start = Instant::now();
    let decoded = decode(&encoded).expect("strand decode");
    let decode_s = start.elapsed().as_secs_f64();
    assert_eq!(decoded.len(), 1);
    assert_eq!(decoded[0].body, data);
    Score { bytes: encoded.len() as u64, encode_s, decode_s }
}
