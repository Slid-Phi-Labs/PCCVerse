//! Strand stores an agent session as typed events.
//!
//! Repeated prompts, tool schemas, and file regions become references.
//! Only new bytes are compressed. Bytes that are already random are stored
//! aside so the compressor does not waste time on them.
//!
//! [`Profile::Hot`] finishes with LZ4. [`Profile::Balanced`] and
//! [`Profile::Cold`] add a symbol table and finish with zstd.

#![deny(unsafe_code)]

mod ffi;
mod symbol;

use std::collections::HashMap;
use std::sync::OnceLock;

const MAGIC: &[u8; 4] = b"STRD";
const VIEW_MAGIC: &[u8; 4] = b"STRC";
const VERSION: u8 = 1;
const CODEC_LZ4: u8 = 1;
const CODEC_ZSTD: u8 = 2;

const MAX_UNCOMPRESSED: usize = 512 * 1024 * 1024;
pub(crate) const MAX_BODY: usize = 256 * 1024 * 1024;
const MAX_EVENTS: usize = 10_000_000;
const CHUNK_MIN: usize = 8 * 1024;
const SLICE_MIN: usize = 64;

const SEG_SIDE: u8 = 0;
const SEG_INLINE: u8 = 1;
const SEG_SYM: u8 = 2;

const BODY_EXACT: u8 = 0;
const BODY_SLICE: u8 = 1;
const BODY_CHUNKS: u8 = 2;
const BODY_WHOLE: u8 = 3;

const SPAN_COPY: u8 = 0;
const SPAN_LIT: u8 = 1;

/// How hard the entropy stage works. References are the same in every profile.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Profile {
    /// References, then LZ4. This is the fast path.
    Hot,
    /// References, a symbol table, then zstd level 3.
    Balanced,
    /// References, a symbol table, then zstd level 19.
    Cold,
}

/// One record in an agent trace.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Event {
    pub ts_us: u64,
    pub kind: Kind,
    pub name: String,
    pub body: Vec<u8>,
}

/// What an event is. The numeric values are part of the file format.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub enum Kind {
    System = 0,
    User = 1,
    Assistant = 2,
    ToolCall = 3,
    ToolResult = 4,
    File = 5,
    Blob = 6,
}

impl Kind {
    fn from_u8(value: u8) -> Result<Kind, Error> {
        Ok(match value {
            0 => Kind::System,
            1 => Kind::User,
            2 => Kind::Assistant,
            3 => Kind::ToolCall,
            4 => Kind::ToolResult,
            5 => Kind::File,
            6 => Kind::Blob,
            _ => return Err(Error::Corrupt),
        })
    }

    pub fn as_str(self) -> &'static str {
        match self {
            Kind::System => "system",
            Kind::User => "user",
            Kind::Assistant => "assistant",
            Kind::ToolCall => "tool_call",
            Kind::ToolResult => "tool_result",
            Kind::File => "file",
            Kind::Blob => "blob",
        }
    }

    pub fn parse(name: &str) -> Option<Kind> {
        Some(match name {
            "system" => Kind::System,
            "user" => Kind::User,
            "assistant" => Kind::Assistant,
            "tool_call" => Kind::ToolCall,
            "tool_result" => Kind::ToolResult,
            "file" => Kind::File,
            "blob" => Kind::Blob,
            _ => return None,
        })
    }
}

/// A piece of a context window.
///
/// `Borrow` points at bytes already stored in the session. `Novel` is new.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Piece {
    Borrow { event: usize, start: usize, len: usize },
    Novel(Vec<u8>),
}

/// Counts from one encode. Useful for checking that repetition became references.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Stats {
    pub input_bytes: usize,
    pub encoded_bytes: usize,
    pub exact: usize,
    pub slices: usize,
    pub chunk_copies: usize,
    pub side_bytes: usize,
    pub symbols: usize,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Error {
    Truncated,
    BadMagic,
    BadVersion,
    BadCodec,
    Corrupt,
    BadRef,
    TooLarge,
    Compress,
    SessionMismatch,
}

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        let message = match self {
            Error::Truncated => "truncated strand frame",
            Error::BadMagic => "not a strand frame",
            Error::BadVersion => "unsupported strand version",
            Error::BadCodec => "unsupported strand codec",
            Error::Corrupt => "corrupt strand frame",
            Error::BadRef => "reference points outside a stored event",
            Error::TooLarge => "frame exceeds the size limit",
            Error::Compress => "compressor failed",
            Error::SessionMismatch => "view was built for a different session",
        };
        f.write_str(message)
    }
}

impl std::error::Error for Error {}

/// Compress a session. The frame decodes by itself.
pub fn encode(events: &[Event], profile: Profile) -> Result<Vec<u8>, Error> {
    Ok(encode_with_stats(events, profile)?.0)
}

/// Compress a session and report how the planner treated it.
pub fn encode_with_stats(events: &[Event], profile: Profile) -> Result<(Vec<u8>, Stats), Error> {
    if events.len() > MAX_EVENTS {
        return Err(Error::TooLarge);
    }
    for event in events {
        if event.body.len() > MAX_BODY || event.name.len() > MAX_BODY {
            return Err(Error::TooLarge);
        }
    }

    let (names, name_ids) = intern_names(events);
    let plans = plan_bodies(events, &name_ids);
    let mut stats = Stats {
        input_bytes: events.iter().map(|e| e.body.len() + e.name.len()).sum(),
        encoded_bytes: 0,
        exact: plans.iter().filter(|p| matches!(p, BodyPlan::Exact { .. })).count(),
        slices: plans.iter().filter(|p| matches!(p, BodyPlan::Slice { .. })).count(),
        chunk_copies: plans
            .iter()
            .map(|p| match p {
                BodyPlan::Chunks { spans } => spans.iter().filter(|s| matches!(s, Span::Copy { .. })).count(),
                _ => 0,
            })
            .sum(),
        side_bytes: 0,
        symbols: 0,
    };

    let table = match profile {
        Profile::Hot => None,
        Profile::Balanced | Profile::Cold => {
            let mut parts = Vec::new();
            for (event, plan) in events.iter().zip(&plans) {
                for range in novel_ranges(event.body.len(), plan) {
                    let slice = &event.body[range];
                    if !slice.is_empty() && !high_entropy(slice) {
                        parts.push(slice);
                    }
                }
            }
            symbol::train(&parts)
        }
    };
    stats.symbols = table.as_ref().map(|t| t.symbols().len()).unwrap_or(0);

    let mut payload = Writer::new();
    payload.u32(names.len() as u32);
    for name in &names {
        payload.u32(name.len() as u32);
        payload.bytes(name.as_bytes());
    }
    let symbols = table.as_ref().map(|t| t.symbols()).unwrap_or(&[]);
    payload.u8(symbols.len() as u8);
    for pattern in symbols {
        payload.u8(pattern.len() as u8);
        payload.bytes(pattern);
    }
    payload.u32(events.len() as u32);
    for event in events {
        payload.u8(event.kind as u8);
    }
    for id in &name_ids {
        payload.varint(u128::from(*id));
    }
    write_timestamps(&mut payload, events);

    let mut side = Vec::new();
    for (event, plan) in events.iter().zip(&plans) {
        write_body(&mut payload, &mut side, &event.body, plan, table.as_ref())?;
    }
    if payload.buf.len() > MAX_UNCOMPRESSED || side.len() > MAX_UNCOMPRESSED {
        return Err(Error::TooLarge);
    }
    stats.side_bytes = side.len();

    let codec = match profile {
        Profile::Hot => CODEC_LZ4,
        Profile::Balanced | Profile::Cold => CODEC_ZSTD,
    };
    let level = match profile {
        Profile::Hot => 0,
        Profile::Balanced => 3,
        Profile::Cold => 19,
    };
    let compressed = compress(codec, level, &payload.buf)?;
    let frame = finish_frame(codec, &compressed, &side);
    stats.encoded_bytes = frame.len();
    Ok((frame, stats))
}

/// Restore a session. Fails on a truncated, oversized, or inconsistent frame.
pub fn decode(frame: &[u8]) -> Result<Vec<Event>, Error> {
    if frame.len() < 10 || &frame[0..4] != MAGIC {
        return Err(if frame.len() >= 4 && &frame[0..4] != MAGIC {
            Error::BadMagic
        } else {
            Error::Truncated
        });
    }
    if frame[4] != VERSION {
        return Err(Error::BadVersion);
    }
    let codec = frame[5];
    let comp_len = read_u32(frame, 6)? as usize;
    if comp_len > MAX_UNCOMPRESSED || frame.len() < 10 + comp_len + 4 {
        return Err(if comp_len > MAX_UNCOMPRESSED {
            Error::TooLarge
        } else {
            Error::Truncated
        });
    }
    let compressed = &frame[10..10 + comp_len];
    let raw_len_at = 10 + comp_len;
    let raw_len = read_u32(frame, raw_len_at)? as usize;
    let raw_at = raw_len_at + 4;
    if raw_len > MAX_UNCOMPRESSED || raw_at + raw_len != frame.len() {
        return Err(if raw_len > MAX_UNCOMPRESSED {
            Error::TooLarge
        } else {
            Error::Corrupt
        });
    }
    let side = &frame[raw_at..];
    let plain = decompress(codec, compressed)?;
    let mut reader = Reader::new(&plain);
    let mut side_reader = Reader::new(side);

    let name_count = reader.u32()? as usize;
    if name_count > reader.remaining() {
        return Err(Error::Corrupt);
    }
    let mut names = Vec::with_capacity(name_count);
    for _ in 0..name_count {
        let len = reader.u32()? as usize;
        if len > MAX_BODY {
            return Err(Error::TooLarge);
        }
        let bytes = reader.bytes(len)?.to_vec();
        let name = String::from_utf8(bytes).map_err(|_| Error::Corrupt)?;
        names.push(name);
    }

    let symbol_count = reader.u8()? as usize;
    let mut symbols = Vec::with_capacity(symbol_count);
    for _ in 0..symbol_count {
        let len = reader.u8()? as usize;
        if !(2..=8).contains(&len) {
            return Err(Error::Corrupt);
        }
        symbols.push(reader.bytes(len)?.to_vec());
    }

    let event_count = reader.u32()? as usize;
    if event_count > MAX_EVENTS || event_count > reader.remaining() {
        return Err(Error::Corrupt);
    }
    let mut kinds = Vec::with_capacity(event_count);
    for _ in 0..event_count {
        kinds.push(Kind::from_u8(reader.u8()?)?);
    }
    let mut name_ids = Vec::with_capacity(event_count);
    for _ in 0..event_count {
        let id = reader.varint()?;
        if id > u128::from(u32::MAX) || id as usize >= names.len() {
            return Err(Error::Corrupt);
        }
        name_ids.push(id as u32);
    }
    let timestamps = read_timestamps(&mut reader, event_count)?;

    let mut events = Vec::with_capacity(event_count);
    for i in 0..event_count {
        let body = read_body(&mut reader, &mut side_reader, &symbols, &events)?;
        events.push(Event {
            ts_us: timestamps[i],
            kind: kinds[i],
            name: names[name_ids[i] as usize].clone(),
            body,
        });
    }
    if reader.remaining() != 0 || side_reader.remaining() != 0 {
        return Err(Error::Corrupt);
    }
    Ok(events)
}

/// Identity of a session. A view carries this so it cannot be applied to another log.
pub fn session_id(events: &[Event]) -> [u8; 16] {
    let mut a = 0x243F6A8885A308D3u64;
    let mut b = 0x13198A2E03707344u64;
    for event in events {
        a = mix(a, event.ts_us);
        a = mix(a, event.kind as u64);
        a = mix_bytes(a, event.name.as_bytes());
        b = mix_bytes(b, &event.body);
        b = mix(b, event.body.len() as u64);
    }
    a = mix(a, events.len() as u64);
    let mut out = [0u8; 16];
    out[..8].copy_from_slice(&a.to_le_bytes());
    out[8..].copy_from_slice(&b.to_le_bytes());
    out
}

/// Encode a context window as references into `session`, plus any new bytes.
pub fn encode_view(session: &[Event], pieces: &[Piece]) -> Result<Vec<u8>, Error> {
    for piece in pieces {
        if let Piece::Borrow { event, start, len } = piece {
            let body = session.get(*event).ok_or(Error::BadRef)?;
            let end = start.checked_add(*len).ok_or(Error::BadRef)?;
            if end > body.body.len() {
                return Err(Error::BadRef);
            }
        }
    }
    let mut writer = Writer::new();
    writer.bytes(VIEW_MAGIC);
    writer.u8(VERSION);
    writer.bytes(&session_id(session));
    writer.varint(pieces.len() as u128);
    for piece in pieces {
        match piece {
            Piece::Borrow { event, start, len } => {
                writer.u8(0);
                writer.varint(*event as u128);
                writer.varint(*start as u128);
                writer.varint(*len as u128);
            }
            Piece::Novel(bytes) => {
                if bytes.len() > MAX_BODY {
                    return Err(Error::TooLarge);
                }
                writer.u8(1);
                writer.varint(bytes.len() as u128);
                writer.bytes(bytes);
            }
        }
    }
    Ok(writer.buf)
}

/// Rebuild the bytes of a context window.
pub fn decode_view(session: &[Event], frame: &[u8]) -> Result<Vec<u8>, Error> {
    let mut reader = Reader::new(frame);
    let magic = reader.bytes(4)?;
    if magic != VIEW_MAGIC {
        return Err(Error::BadMagic);
    }
    if reader.u8()? != VERSION {
        return Err(Error::BadVersion);
    }
    let mut id = [0u8; 16];
    id.copy_from_slice(reader.bytes(16)?);
    if id != session_id(session) {
        return Err(Error::SessionMismatch);
    }
    let count = reader.varint()?;
    if count > MAX_EVENTS as u128 {
        return Err(Error::TooLarge);
    }
    let mut out = Vec::new();
    for _ in 0..count {
        match reader.u8()? {
            0 => {
                let event = varint_usize(&mut reader)?;
                let start = varint_usize(&mut reader)?;
                let len = varint_usize(&mut reader)?;
                let body = session.get(event).ok_or(Error::BadRef)?;
                let end = start.checked_add(len).ok_or(Error::BadRef)?;
                if end > body.body.len() {
                    return Err(Error::BadRef);
                }
                out.extend_from_slice(&body.body[start..end]);
            }
            1 => {
                let len = varint_usize(&mut reader)?;
                if len > MAX_BODY {
                    return Err(Error::TooLarge);
                }
                out.extend_from_slice(reader.bytes(len)?);
            }
            _ => return Err(Error::Corrupt),
        }
    }
    if reader.remaining() != 0 {
        return Err(Error::Corrupt);
    }
    Ok(out)
}

#[derive(Debug)]
enum BodyPlan {
    Exact { index: u32 },
    Slice { index: u32, prefix: u32 },
    Chunks { spans: Vec<Span> },
    Whole,
}

#[derive(Debug)]
enum Span {
    Copy { index: u32, start: u32, len: u32 },
    Lit { off: u32, len: u32 },
}

fn plan_bodies(events: &[Event], name_ids: &[u32]) -> Vec<BodyPlan> {
    let mut exact: HashMap<(u64, u32), u32> = HashMap::new();
    let mut chunks: HashMap<(u64, u32), (u32, u32)> = HashMap::new();
    let mut last_name: HashMap<u32, u32> = HashMap::new();
    let mut last_prefix: HashMap<[u8; 16], u32> = HashMap::new();
    let mut last_system: Option<u32> = None;
    let mut plans = Vec::with_capacity(events.len());

    for (index, event) in events.iter().enumerate() {
        let index_u = index as u32;
        let plan = choose_plan(event, index_u, events, name_ids[index], &exact, &chunks, &last_name, &last_prefix, last_system);
        if event.body.len() >= CHUNK_MIN {
            for (off, len) in split_chunks(&event.body) {
                let bytes = &event.body[off as usize..(off + len) as usize];
                chunks.entry((hash64(bytes), len)).or_insert((index_u, off));
            }
        }
        exact.entry((hash64(&event.body), event.body.len() as u32)).or_insert(index_u);
        last_name.insert(name_ids[index], index_u);
        if event.body.len() >= 16 {
            let mut key = [0u8; 16];
            key.copy_from_slice(&event.body[..16]);
            last_prefix.insert(key, index_u);
        }
        if event.kind == Kind::System {
            last_system = Some(index_u);
        }
        plans.push(plan);
    }
    plans
}

fn choose_plan(
    event: &Event,
    index: u32,
    events: &[Event],
    name_id: u32,
    exact: &HashMap<(u64, u32), u32>,
    chunks: &HashMap<(u64, u32), (u32, u32)>,
    last_name: &HashMap<u32, u32>,
    last_prefix: &HashMap<[u8; 16], u32>,
    last_system: Option<u32>,
) -> BodyPlan {
    let body = &event.body;
    if let Some(&prior) = exact.get(&(hash64(body), body.len() as u32)) {
        if events[prior as usize].body.as_slice() == body {
            return BodyPlan::Exact { index: prior };
        }
    }

    let mut best_cost = body.len();
    let mut best = BodyPlan::Whole;

    let mut candidates = Vec::new();
    if let Some(&id) = last_name.get(&name_id) {
        candidates.push(id);
    }
    if let Some(id) = last_system {
        candidates.push(id);
    }
    if body.len() >= 16 {
        let mut key = [0u8; 16];
        key.copy_from_slice(&body[..16]);
        if let Some(&id) = last_prefix.get(&key) {
            candidates.push(id);
        }
    }
    candidates.sort_unstable();
    candidates.dedup();
    for id in candidates {
        if id >= index {
            continue;
        }
        let prior = &events[id as usize].body;
        let shared = common_prefix(prior, body);
        if shared < SLICE_MIN {
            continue;
        }
        if shared == body.len() && prior.len() == body.len() {
            return BodyPlan::Exact { index: id };
        }
        let cost = (body.len() - shared).saturating_add(8);
        if cost < best_cost {
            best_cost = cost;
            best = BodyPlan::Slice { index: id, prefix: shared as u32 };
        }
    }

    if body.len() >= CHUNK_MIN {
        if let Some((spans, cost)) = chunk_plan(body, events, chunks) {
            if cost < best_cost {
                best = BodyPlan::Chunks { spans };
            }
        }
    }
    best
}

fn chunk_plan(body: &[u8], events: &[Event], chunks: &HashMap<(u64, u32), (u32, u32)>) -> Option<(Vec<Span>, usize)> {
    let mut spans = Vec::new();
    let mut copies = 0usize;
    let mut novel = 0usize;
    for (off, len) in split_chunks(body) {
        let slice = &body[off as usize..(off + len) as usize];
        let hit = chunks.get(&(hash64(slice), len)).and_then(|&(idx, start)| {
            let prior = events.get(idx as usize)?;
            let start_us = start as usize;
            let end = start_us.checked_add(len as usize)?;
            if end <= prior.body.len() && prior.body[start_us..end] == *slice {
                Some((idx, start))
            } else {
                None
            }
        });
        if let Some((idx, start)) = hit {
            spans.push(Span::Copy { index: idx, start, len });
            copies += 1;
        } else if let Some(Span::Lit { len: prev, .. }) = spans.last_mut() {
            *prev += len;
            novel += len as usize;
        } else {
            spans.push(Span::Lit { off, len });
            novel += len as usize;
        }
    }
    if copies == 0 {
        return None;
    }
    let cost = novel + spans.len() * 6;
    Some((spans, cost))
}

fn novel_ranges(len: usize, plan: &BodyPlan) -> Vec<std::ops::Range<usize>> {
    match plan {
        BodyPlan::Exact { .. } => Vec::new(),
        BodyPlan::Slice { prefix, .. } => {
            let prefix = *prefix as usize;
            if prefix < len { vec![prefix..len] } else { Vec::new() }
        }
        BodyPlan::Whole => vec![0..len],
        BodyPlan::Chunks { spans } => spans
            .iter()
            .filter_map(|span| match span {
                Span::Lit { off, len } => Some(*off as usize..(*off as usize + *len as usize)),
                Span::Copy { .. } => None,
            })
            .collect(),
    }
}

fn write_body(
    payload: &mut Writer,
    side: &mut Vec<u8>,
    body: &[u8],
    plan: &BodyPlan,
    table: Option<&symbol::Table>,
) -> Result<(), Error> {
    match plan {
        BodyPlan::Exact { index } => {
            payload.u8(BODY_EXACT);
            payload.varint(u128::from(*index));
        }
        BodyPlan::Slice { index, prefix } => {
            payload.u8(BODY_SLICE);
            payload.varint(u128::from(*index));
            payload.varint(u128::from(*prefix));
            let prefix = *prefix as usize;
            if prefix > body.len() {
                return Err(Error::BadRef);
            }
            write_segment(payload, side, &body[prefix..], table);
        }
        BodyPlan::Whole => {
            payload.u8(BODY_WHOLE);
            write_segment(payload, side, body, table);
        }
        BodyPlan::Chunks { spans } => {
            payload.u8(BODY_CHUNKS);
            payload.varint(spans.len() as u128);
            for span in spans {
                match span {
                    Span::Copy { index, start, len } => {
                        payload.u8(SPAN_COPY);
                        payload.varint(u128::from(*index));
                        payload.varint(u128::from(*start));
                        payload.varint(u128::from(*len));
                    }
                    Span::Lit { off, len } => {
                        payload.u8(SPAN_LIT);
                        let start = *off as usize;
                        let end = start + *len as usize;
                        write_segment(payload, side, &body[start..end], table);
                    }
                }
            }
        }
    }
    Ok(())
}

fn write_segment(payload: &mut Writer, side: &mut Vec<u8>, data: &[u8], table: Option<&symbol::Table>) {
    if data.is_empty() {
        payload.u8(SEG_INLINE);
        payload.varint(0);
        return;
    }
    if high_entropy(data) {
        payload.u8(SEG_SIDE);
        payload.varint(data.len() as u128);
        side.extend_from_slice(data);
        return;
    }
    if let Some(table) = table {
        let coded = table.encode(data);
        if coded.len() < data.len() {
            payload.u8(SEG_SYM);
            payload.varint(coded.len() as u128);
            payload.bytes(&coded);
            return;
        }
    }
    payload.u8(SEG_INLINE);
    payload.varint(data.len() as u128);
    payload.bytes(data);
}

fn read_body(
    reader: &mut Reader<'_>,
    side: &mut Reader<'_>,
    symbols: &[Vec<u8>],
    done: &[Event],
) -> Result<Vec<u8>, Error> {
    match reader.u8()? {
        BODY_EXACT => {
            let index = varint_usize(reader)?;
            let prior = done.get(index).ok_or(Error::BadRef)?;
            Ok(prior.body.clone())
        }
        BODY_SLICE => {
            let index = varint_usize(reader)?;
            let prefix = varint_usize(reader)?;
            let prior = done.get(index).ok_or(Error::BadRef)?;
            if prefix > prior.body.len() {
                return Err(Error::BadRef);
            }
            let mut body = prior.body[..prefix].to_vec();
            body.extend(read_segment(reader, side, symbols)?);
            Ok(body)
        }
        BODY_WHOLE => read_segment(reader, side, symbols),
        BODY_CHUNKS => {
            let count = varint_usize(reader)?;
            if count > MAX_BODY {
                return Err(Error::TooLarge);
            }
            let mut body = Vec::new();
            for _ in 0..count {
                match reader.u8()? {
                    SPAN_COPY => {
                        let index = varint_usize(reader)?;
                        let start = varint_usize(reader)?;
                        let len = varint_usize(reader)?;
                        let prior = done.get(index).ok_or(Error::BadRef)?;
                        let end = start.checked_add(len).ok_or(Error::BadRef)?;
                        if end > prior.body.len() || body.len().saturating_add(len) > MAX_BODY {
                            return Err(if body.len().saturating_add(len) > MAX_BODY {
                                Error::TooLarge
                            } else {
                                Error::BadRef
                            });
                        }
                        body.extend_from_slice(&prior.body[start..end]);
                    }
                    SPAN_LIT => {
                        let lit = read_segment(reader, side, symbols)?;
                        if body.len().saturating_add(lit.len()) > MAX_BODY {
                            return Err(Error::TooLarge);
                        }
                        body.extend(lit);
                    }
                    _ => return Err(Error::Corrupt),
                }
            }
            Ok(body)
        }
        _ => Err(Error::Corrupt),
    }
}

fn read_segment(reader: &mut Reader<'_>, side: &mut Reader<'_>, symbols: &[Vec<u8>]) -> Result<Vec<u8>, Error> {
    match reader.u8()? {
        SEG_SIDE => {
            let len = varint_usize(reader)?;
            if len > MAX_BODY {
                return Err(Error::TooLarge);
            }
            Ok(side.bytes(len)?.to_vec())
        }
        SEG_INLINE => {
            let len = varint_usize(reader)?;
            if len > MAX_BODY {
                return Err(Error::TooLarge);
            }
            Ok(reader.bytes(len)?.to_vec())
        }
        SEG_SYM => {
            let len = varint_usize(reader)?;
            if len > MAX_BODY {
                return Err(Error::TooLarge);
            }
            let codes = reader.bytes(len)?;
            symbol::decode(codes, symbols).map_err(|_| Error::Corrupt)
        }
        _ => Err(Error::Corrupt),
    }
}

fn finish_frame(codec: u8, compressed: &[u8], side: &[u8]) -> Vec<u8> {
    let mut frame = Vec::with_capacity(10 + compressed.len() + 4 + side.len());
    frame.extend_from_slice(MAGIC);
    frame.push(VERSION);
    frame.push(codec);
    frame.extend_from_slice(&(compressed.len() as u32).to_le_bytes());
    frame.extend_from_slice(compressed);
    frame.extend_from_slice(&(side.len() as u32).to_le_bytes());
    frame.extend_from_slice(side);
    frame
}

fn compress(codec: u8, level: i32, payload: &[u8]) -> Result<Vec<u8>, Error> {
    match codec {
        CODEC_LZ4 => Ok(lz4_flex::compress_prepend_size(payload)),
        CODEC_ZSTD => {
            let mut out = Vec::new();
            out.extend_from_slice(&(payload.len() as u32).to_le_bytes());
            let compressed = zstd::stream::encode_all(payload, level).map_err(|_| Error::Compress)?;
            out.extend_from_slice(&compressed);
            Ok(out)
        }
        _ => Err(Error::BadCodec),
    }
}

fn decompress(codec: u8, data: &[u8]) -> Result<Vec<u8>, Error> {
    match codec {
        CODEC_LZ4 => {
            if data.len() < 4 {
                return Err(Error::Truncated);
            }
            let size = u32::from_le_bytes(data[0..4].try_into().unwrap()) as usize;
            if size > MAX_UNCOMPRESSED {
                return Err(Error::TooLarge);
            }
            lz4_flex::decompress_size_prepended(data).map_err(|_| Error::Corrupt)
        }
        CODEC_ZSTD => {
            if data.len() < 4 {
                return Err(Error::Truncated);
            }
            let size = u32::from_le_bytes(data[0..4].try_into().unwrap()) as usize;
            if size > MAX_UNCOMPRESSED {
                return Err(Error::TooLarge);
            }
            let plain = zstd::stream::decode_all(&data[4..]).map_err(|_| Error::Corrupt)?;
            if plain.len() != size {
                return Err(Error::Corrupt);
            }
            Ok(plain)
        }
        _ => Err(Error::BadCodec),
    }
}

fn intern_names(events: &[Event]) -> (Vec<String>, Vec<u32>) {
    let mut map: HashMap<String, u32> = HashMap::new();
    let mut names = Vec::new();
    let mut ids = Vec::with_capacity(events.len());
    for event in events {
        let id = if let Some(&id) = map.get(&event.name) {
            id
        } else {
            let id = names.len() as u32;
            names.push(event.name.clone());
            map.insert(event.name.clone(), id);
            id
        };
        ids.push(id);
    }
    (names, ids)
}

fn write_timestamps(payload: &mut Writer, events: &[Event]) {
    let mut prev_ts = 0i128;
    let mut prev_delta = 0i128;
    for event in events {
        let ts = event.ts_us as i128;
        let delta = ts - prev_ts;
        let dod = delta - prev_delta;
        payload.varint(zigzag_encode(dod));
        prev_delta = delta;
        prev_ts = ts;
    }
}

fn read_timestamps(reader: &mut Reader<'_>, count: usize) -> Result<Vec<u64>, Error> {
    let mut out = Vec::with_capacity(count);
    let mut prev_ts = 0i128;
    let mut prev_delta = 0i128;
    for _ in 0..count {
        let dod = zigzag_decode(reader.varint()?);
        let delta = prev_delta + dod;
        let ts = prev_ts + delta;
        if ts < 0 || ts > u64::MAX as i128 {
            return Err(Error::Corrupt);
        }
        out.push(ts as u64);
        prev_delta = delta;
        prev_ts = ts;
    }
    Ok(out)
}

fn high_entropy(data: &[u8]) -> bool {
    if data.len() <= 256 {
        return false;
    }
    let mut counts = [0u32; 256];
    let step = (data.len() / 1024).max(1);
    let mut seen = 0u32;
    for byte in data.iter().step_by(step) {
        counts[*byte as usize] += 1;
        seen += 1;
    }
    let mut entropy = 0.0f64;
    for count in counts {
        if count == 0 {
            continue;
        }
        let p = f64::from(count) / f64::from(seen);
        entropy -= p * p.log2();
    }
    entropy > 7.2
}

fn common_prefix(left: &[u8], right: &[u8]) -> usize {
    let limit = left.len().min(right.len());
    for i in 0..limit {
        if left[i] != right[i] {
            return i;
        }
    }
    limit
}

fn split_chunks(data: &[u8]) -> Vec<(u32, u32)> {
    const MIN: usize = 2048;
    const MAX: usize = 16384;
    const MASK: u64 = (1 << 13) - 1;
    let gear = gear_table();
    let mut out = Vec::new();
    let mut start = 0usize;
    while start < data.len() {
        let max_end = (start + MAX).min(data.len());
        let mut pos = (start + MIN).min(data.len());
        let mut cut = max_end;
        let mut hash = 0u64;
        while pos < max_end {
            hash = (hash << 1).wrapping_add(gear[data[pos] as usize]);
            pos += 1;
            if hash & MASK == 0 {
                cut = pos;
                break;
            }
        }
        if cut <= start {
            cut = (start + 1).min(data.len());
        }
        out.push((start as u32, (cut - start) as u32));
        start = cut;
    }
    out
}

fn gear_table() -> &'static [u64; 256] {
    static TABLE: OnceLock<[u64; 256]> = OnceLock::new();
    TABLE.get_or_init(|| {
        let mut state = 0x9E3779B97F4A7C15u64;
        let mut table = [0u64; 256];
        for entry in &mut table {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            *entry = state;
        }
        table
    })
}

fn hash64(data: &[u8]) -> u64 {
    let mut hash = 0x9E3779B185EBCA87u64 ^ data.len() as u64;
    let mut chunks = data.chunks_exact(8);
    for chunk in chunks.by_ref() {
        let word = u64::from_le_bytes(chunk.try_into().unwrap());
        hash ^= word;
        hash = hash.wrapping_mul(0x517C_C1B7_2722_0A95);
        hash ^= hash >> 32;
    }
    for &byte in chunks.remainder() {
        hash ^= u64::from(byte);
        hash = hash.wrapping_mul(0x517C_C1B7_2722_0A95);
    }
    hash ^= hash >> 33;
    hash = hash.wrapping_mul(0xFF51_AFD7_ED55_8CCD);
    hash ^= hash >> 33;
    hash
}

fn zigzag_encode(value: i128) -> u128 {
    ((value << 1) ^ (value >> 127)) as u128
}

fn zigzag_decode(value: u128) -> i128 {
    ((value >> 1) as i128) ^ -((value & 1) as i128)
}

fn mix(hash: u64, value: u64) -> u64 {
    let mut hash = hash ^ value.wrapping_mul(0x9E3779B185EBCA87);
    hash ^= hash >> 33;
    hash = hash.wrapping_mul(0xFF51AFD7ED558CCD);
    hash ^ (hash >> 33)
}

fn mix_bytes(mut hash: u64, bytes: &[u8]) -> u64 {
    for &byte in bytes {
        hash = mix(hash, u64::from(byte));
    }
    hash
}

fn varint_usize(reader: &mut Reader<'_>) -> Result<usize, Error> {
    let value = reader.varint()?;
    if value > usize::MAX as u128 {
        return Err(Error::TooLarge);
    }
    Ok(value as usize)
}

fn read_u32(data: &[u8], at: usize) -> Result<u32, Error> {
    let bytes = data.get(at..at + 4).ok_or(Error::Truncated)?;
    Ok(u32::from_le_bytes(bytes.try_into().unwrap()))
}

struct Writer {
    buf: Vec<u8>,
}

impl Writer {
    fn new() -> Writer {
        Writer { buf: Vec::new() }
    }

    fn u8(&mut self, value: u8) {
        self.buf.push(value);
    }

    fn u32(&mut self, value: u32) {
        self.buf.extend_from_slice(&value.to_le_bytes());
    }

    fn bytes(&mut self, bytes: &[u8]) {
        self.buf.extend_from_slice(bytes);
    }

    fn varint(&mut self, mut value: u128) {
        loop {
            let mut byte = (value & 0x7f) as u8;
            value >>= 7;
            if value != 0 {
                byte |= 0x80;
            }
            self.buf.push(byte);
            if value == 0 {
                break;
            }
        }
    }
}

struct Reader<'a> {
    data: &'a [u8],
    at: usize,
}

impl<'a> Reader<'a> {
    fn new(data: &'a [u8]) -> Reader<'a> {
        Reader { data, at: 0 }
    }

    fn remaining(&self) -> usize {
        self.data.len().saturating_sub(self.at)
    }

    fn u8(&mut self) -> Result<u8, Error> {
        let byte = *self.data.get(self.at).ok_or(Error::Truncated)?;
        self.at += 1;
        Ok(byte)
    }

    fn u32(&mut self) -> Result<u32, Error> {
        let bytes = self.bytes(4)?;
        Ok(u32::from_le_bytes(bytes.try_into().unwrap()))
    }

    fn bytes(&mut self, len: usize) -> Result<&'a [u8], Error> {
        let end = self.at.checked_add(len).ok_or(Error::TooLarge)?;
        let bytes = self.data.get(self.at..end).ok_or(Error::Truncated)?;
        self.at = end;
        Ok(bytes)
    }

    fn varint(&mut self) -> Result<u128, Error> {
        let mut value = 0u128;
        let mut shift = 0u32;
        loop {
            if shift > 127 {
                return Err(Error::Corrupt);
            }
            let byte = self.u8()?;
            let piece = u128::from(byte & 0x7f);
            let Some(shifted) = piece.checked_shl(shift) else {
                return Err(Error::Corrupt);
            };
            value |= shifted;
            if byte & 0x80 == 0 {
                return Ok(value);
            }
            shift += 7;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn roundtrip(events: &[Event]) {
        for profile in [Profile::Hot, Profile::Balanced, Profile::Cold] {
            let encoded = encode(events, profile).expect("encode");
            let decoded = decode(&encoded).expect("decode");
            assert_eq!(&decoded, events, "{profile:?}");
        }
    }

    fn event(ts: u64, kind: Kind, name: &str, body: &[u8]) -> Event {
        Event {
            ts_us: ts,
            kind,
            name: name.to_string(),
            body: body.to_vec(),
        }
    }

    #[test]
    fn empty_session() {
        roundtrip(&[]);
    }

    #[test]
    fn unicode_and_timestamps() {
        let events = vec![
            event(0, Kind::System, "sys", "héllo 🤖".as_bytes()),
            event(10, Kind::User, "sys", b""),
            event(20, Kind::Assistant, "chat", b"steady"),
            event(1_000, Kind::ToolResult, "search", b"back"),
            event(1_000, Kind::User, "chat", b"same time"),
            event(5, Kind::Blob, "x", b"rewind"),
            event(u64::MAX, Kind::File, "x", b"end"),
        ];
        roundtrip(&events);
    }

    #[test]
    fn exact_repeat_is_a_reference() {
        let body = vec![b'a'; 400];
        let events = vec![
            event(1, Kind::System, "prompt", &body),
            event(2, Kind::System, "prompt", &body),
        ];
        let (encoded, stats) = encode_with_stats(&events, Profile::Hot).unwrap();
        assert!(stats.exact >= 1);
        assert!(encoded.len() < body.len());
        assert_eq!(decode(&encoded).unwrap(), events);
    }

    #[test]
    fn shared_prefix_is_a_slice() {
        let mut prompt = vec![b'p'; 300];
        let extended = {
            let mut copy = prompt.clone();
            copy.extend_from_slice(b" and then the user asked a new question");
            copy
        };
        prompt.extend_from_slice(b"BASE");
        let events = vec![
            event(1, Kind::System, "prompt", &prompt),
            event(2, Kind::User, "prompt", &extended),
        ];
        let (_encoded, stats) = encode_with_stats(&events, Profile::Hot).unwrap();
        assert!(stats.slices >= 1, "{stats:?}");
        roundtrip(&events);
    }

    #[test]
    fn edited_file_reuses_chunks() {
        let mut file = vec![0u8; 50_000];
        for (i, byte) in file.iter_mut().enumerate() {
            *byte = b"abcdefghijklmnopqrstuvwxyz"[i % 26];
        }
        let mut edited = file.clone();
        edited[20_000..21_000].fill(b'Z');
        let events = vec![
            event(1, Kind::File, "main.rs", &file),
            event(2, Kind::File, "main.rs", &edited),
        ];
        let (_encoded, stats) = encode_with_stats(&events, Profile::Balanced).unwrap();
        assert!(stats.chunk_copies > 0, "{stats:?}");
        roundtrip(&events);
    }

    #[test]
    fn random_blob_roundtrips() {
        let mut blob = vec![0u8; 8_000];
        let mut state = 0x1234_5678u32;
        for byte in &mut blob {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            *byte = (state >> 3) as u8;
        }
        let events = vec![event(7, Kind::Blob, "img", &blob)];
        roundtrip(&events);
    }

    #[test]
    fn mixed_random_session() {
        let mut state = 0xC0FFEE_u64;
        let mut next = || {
            state = state.wrapping_mul(6364136223846793005).wrapping_add(1);
            state
        };
        let pool = [
            b"ok".to_vec(),
            b"The function returns the previous tool result unchanged.".to_vec(),
            vec![b'q'; 90],
        ];
        let mut events: Vec<Event> = Vec::new();
        for i in 0..40 {
            let roll = next();
            let body = if roll % 3 == 0 && !events.is_empty() {
                events[(roll as usize) % events.len()].body.clone()
            } else if roll % 5 == 0 {
                pool[(roll as usize) % pool.len()].clone()
            } else {
                format!("turn {i} token {}", roll % 10_000).into_bytes()
            };
            let kind = match roll % 7 {
                0 => Kind::System,
                1 => Kind::User,
                2 => Kind::Assistant,
                3 => Kind::ToolCall,
                4 => Kind::ToolResult,
                5 => Kind::File,
                _ => Kind::Blob,
            };
            events.push(event(roll % 50_000, kind, if roll % 2 == 0 { "tool" } else { "" }, &body));
        }
        roundtrip(&events);
    }

    #[test]
    fn view_is_pointers() {
        let prompt = vec![b'S'; 5_000];
        let reply = b"ship it".to_vec();
        let events = vec![
            event(1, Kind::System, "s", &prompt),
            event(2, Kind::Assistant, "a", &reply),
        ];
        let pieces = vec![
            Piece::Borrow { event: 0, start: 0, len: prompt.len() },
            Piece::Borrow { event: 1, start: 0, len: reply.len() },
            Piece::Novel(b"now".to_vec()),
        ];
        let view = encode_view(&events, &pieces).unwrap();
        assert!(view.len() < 80, "{}", view.len());
        let built = decode_view(&events, &view).unwrap();
        let mut expect = prompt.clone();
        expect.extend_from_slice(&reply);
        expect.extend_from_slice(b"now");
        assert_eq!(built, expect);
        let mut other = events.clone();
        other[1].body.push(b'!');
        assert_eq!(decode_view(&other, &view).unwrap_err(), Error::SessionMismatch);
    }

    #[test]
    fn rejects_garbage() {
        assert_eq!(decode(b"").unwrap_err(), Error::Truncated);
        assert_eq!(decode(b"XXXXYYYYYYYY").unwrap_err(), Error::BadMagic);
        let encoded = encode(&[event(1, Kind::User, "u", b"hi")], Profile::Hot).unwrap();
        assert!(decode(&encoded[..encoded.len() / 2]).is_err());
    }
}
