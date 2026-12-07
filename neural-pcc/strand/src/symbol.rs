//! Static symbol table for repetitive agent text.
//!
//! Symbols are built by pair-merge (the same family as Re-Pair and FSST):
//! frequent adjacent chunks, up to 8 bytes, become one code. Given that
//! table, a short dynamic program picks the encoding with the fewest output
//! bytes. Code 255 is an escape followed by one raw byte, so every input
//! round-trips even when the table has no useful match.

use std::collections::HashMap;

const ESCAPE: u8 = 255;
const NONE: u32 = u32::MAX;
const MAX_SYMBOLS: usize = 255;
const MAX_SYMBOL_LEN: usize = 8;
const SAMPLE_BYTES: usize = 48 * 1024;

pub struct Table {
    symbols: Vec<Vec<u8>>,
    next: Vec<[u32; 256]>,
    term: Vec<Option<u8>>,
}

impl Table {
    pub fn symbols(&self) -> &[Vec<u8>] {
        &self.symbols
    }

    pub fn encode(&self, data: &[u8]) -> Vec<u8> {
        if data.is_empty() || self.symbols.is_empty() {
            return escape_all(data);
        }
        if data.len() > 1_000_000 {
            greedy(data, self)
        } else {
            optimal(data, self)
        }
    }
}

pub fn train(parts: &[&[u8]]) -> Option<Table> {
    let mut seq: Vec<u32> = Vec::new();
    let mut used = 0usize;
    for part in parts {
        if used >= SAMPLE_BYTES {
            break;
        }
        let take = (SAMPLE_BYTES - used).min(part.len());
        if take == 0 {
            continue;
        }
        if !seq.is_empty() {
            seq.push(u32::MAX);
        }
        seq.extend(part[..take].iter().copied().map(u32::from));
        used += take;
    }
    if used < 32 || seq.len() < 2 {
        return None;
    }

    let mut bytes: Vec<Vec<u8>> = (0..256).map(|i| vec![i as u8]).collect();
    let mut learned: Vec<Vec<u8>> = Vec::new();

    while learned.len() < MAX_SYMBOLS {
        let mut counts: HashMap<(u32, u32), u32> = HashMap::new();
        for w in seq.windows(2) {
            let (a, b) = (w[0], w[1]);
            if a == u32::MAX || b == u32::MAX {
                continue;
            }
            let combined = bytes[a as usize].len() + bytes[b as usize].len();
            if combined > MAX_SYMBOL_LEN {
                continue;
            }
            *counts.entry((a, b)).or_default() += 1;
        }
        let Some(((a, b), count)) = best_pair(&counts) else {
            break;
        };
        let combined = bytes[a as usize].len() + bytes[b as usize].len();
        let saved = (combined - 1) as u32 * count;
        if count < 4 || saved < 16 {
            break;
        }
        let mut pattern = bytes[a as usize].clone();
        pattern.extend_from_slice(&bytes[b as usize]);
        let id = bytes.len() as u32;
        bytes.push(pattern.clone());
        learned.push(pattern);

        let mut next_seq = Vec::with_capacity(seq.len());
        let mut i = 0;
        while i < seq.len() {
            if i + 1 < seq.len() && seq[i] == a && seq[i + 1] == b {
                next_seq.push(id);
                i += 2;
            } else {
                next_seq.push(seq[i]);
                i += 1;
            }
        }
        seq = next_seq;
    }

    if learned.is_empty() {
        None
    } else {
        Some(Table::from_symbols(learned))
    }
}

pub fn decode(codes: &[u8], symbols: &[Vec<u8>]) -> Result<Vec<u8>, ()> {
    let mut out = Vec::new();
    let mut i = 0;
    while i < codes.len() {
        let code = codes[i];
        i += 1;
        if code == ESCAPE {
            let raw = *codes.get(i).ok_or(())?;
            i += 1;
            out.push(raw);
        } else {
            let symbol = symbols.get(code as usize).ok_or(())?;
            if out.len().saturating_add(symbol.len()) > crate::MAX_BODY {
                return Err(());
            }
            out.extend_from_slice(symbol);
        }
    }
    Ok(out)
}

impl Table {
    fn from_symbols(symbols: Vec<Vec<u8>>) -> Table {
        let mut next = vec![[NONE; 256]];
        let mut term = vec![None];
        for (code, symbol) in symbols.iter().enumerate() {
            if symbol.len() < 2 || symbol.len() > MAX_SYMBOL_LEN || code > 254 {
                continue;
            }
            let mut node = 0usize;
            for &byte in symbol {
                let child = next[node][byte as usize];
                if child == NONE {
                    let id = next.len() as u32;
                    next.push([NONE; 256]);
                    term.push(None);
                    next[node][byte as usize] = id;
                    node = id as usize;
                } else {
                    node = child as usize;
                }
            }
            term[node] = Some(code as u8);
        }
        Table { symbols, next, term }
    }
}

fn best_pair(counts: &HashMap<(u32, u32), u32>) -> Option<((u32, u32), u32)> {
    let mut best: Option<((u32, u32), u32)> = None;
    for (&pair, &count) in counts {
        match best {
            None => best = Some((pair, count)),
            Some((best_pair, best_count)) => {
                if count > best_count || (count == best_count && pair < best_pair) {
                    best = Some((pair, count));
                }
            }
        }
    }
    best
}

fn escape_all(data: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(data.len().saturating_mul(2));
    for &byte in data {
        out.push(ESCAPE);
        out.push(byte);
    }
    out
}

fn optimal(data: &[u8], table: &Table) -> Vec<u8> {
    let n = data.len();
    let mut cost = vec![u32::MAX / 4; n + 1];
    let mut choice_code = vec![ESCAPE; n];
    let mut choice_len = vec![1u8; n];
    cost[n] = 0;
    for i in (0..n).rev() {
        let mut best = cost[i + 1].saturating_add(2);
        let mut best_code = ESCAPE;
        let mut best_len = 1u8;
        let mut node = 0usize;
        let mut depth = 0usize;
        while i + depth < n && depth < MAX_SYMBOL_LEN {
            let child = table.next[node][data[i + depth] as usize];
            if child == NONE {
                break;
            }
            node = child as usize;
            depth += 1;
            if let Some(code) = table.term[node] {
                let candidate = cost[i + depth].saturating_add(1);
                if candidate < best {
                    best = candidate;
                    best_code = code;
                    best_len = depth as u8;
                }
            }
        }
        cost[i] = best;
        choice_code[i] = best_code;
        choice_len[i] = best_len;
    }

    let mut out = Vec::with_capacity(cost[0] as usize);
    let mut i = 0;
    while i < n {
        if choice_code[i] == ESCAPE {
            out.push(ESCAPE);
            out.push(data[i]);
            i += 1;
        } else {
            out.push(choice_code[i]);
            i += choice_len[i] as usize;
        }
    }
    out
}

fn greedy(data: &[u8], table: &Table) -> Vec<u8> {
    let mut out = Vec::new();
    let mut i = 0;
    while i < data.len() {
        let mut node = 0usize;
        let mut depth = 0usize;
        let mut best_depth = 0usize;
        let mut best_code = ESCAPE;
        while i + depth < data.len() && depth < MAX_SYMBOL_LEN {
            let child = table.next[node][data[i + depth] as usize];
            if child == NONE {
                break;
            }
            node = child as usize;
            depth += 1;
            if let Some(code) = table.term[node] {
                best_depth = depth;
                best_code = code;
            }
        }
        if best_depth == 0 {
            out.push(ESCAPE);
            out.push(data[i]);
            i += 1;
        } else {
            out.push(best_code);
            i += best_depth;
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn repetitive_text_roundtrips_and_shrinks() {
        let unit = b"The tool result said status=ok path=/src/main.rs. ";
        let mut text = Vec::new();
        for _ in 0..80 {
            text.extend_from_slice(unit);
        }
        let table = train(&[&text]).expect("table");
        let coded = table.encode(&text);
        assert!(coded.len() < text.len());
        let back = decode(&coded, table.symbols()).expect("decode");
        assert_eq!(back, text);
    }
}
