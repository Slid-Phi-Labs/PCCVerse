// Bit-flip resilience benchmark: original ZRW vs ZRW-Heal.
// Usage: node bench_heal.mjs [trials]   (default 100; repair is brute force, so this takes a few minutes)
import { ZeroRangeWave } from './index.mjs';
import { encode, decode } from './heal.mjs';
const N = Number(process.argv[2] || 100);
let seed = 7; const rnd = () => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed / 0x7fffffff; };
// Synthetic sensor-style series: flats, +/-1 steps, occasional jumps.
const data = []; let v = 100;
for (let i = 0; i < 5000; i++) { const m = rnd(); if (m < 0.3) {} else if (m < 0.55) v += 1; else if (m < 0.7) v -= 1; else v += Math.round((rnd() - 0.5) * 20); data.push(v); }
const n = data.length;
function trial(bits, dec, label, flips) {
  const clean = dec(bits); const ok = clean.length === n && clean.every((x, i) => x === data[i]);
  let tot = 0, worst = 0, perfect = 0;
  for (let t = 0; t < N; t++) {
    const b = bits.slice(); for (let f = 0; f < flips; f++) { const p = Math.floor(rnd() * b.length); b[p] ^= 1; }
    let out; try { out = dec(b); } catch { out = []; }
    let w = 0; for (let i = 0; i < n; i++) if (out[i] !== data[i]) w++;
    tot += w; worst = Math.max(worst, w); if (!w) perfect++;
  }
  console.log(`| ${label} | ${flips} | ${(bits.length / n).toFixed(2)} | ${ok} | ${(tot / N).toFixed(1)} | ${worst} | ${(100 * perfect / N).toFixed(0)}% |`);
}
const z = new ZeroRangeWave();
const zb = z.encodeBits(data);
console.log(`${n} values, ${N} trials per row\n`);
console.log('| codec | flips | bits/value | clean roundtrip | avg bad values | worst | fully recovered |');
console.log('|---|---|---|---|---|---|---|');
for (const flips of [1, 3, 10]) {
  trial(zb, b => z.decodeBits(b), 'ZRW', flips);
  for (const B of [64, 128, 256]) trial(encode(data, B), b => decode(b, n, B), `ZRW-Heal B=${B}`, flips);
}
