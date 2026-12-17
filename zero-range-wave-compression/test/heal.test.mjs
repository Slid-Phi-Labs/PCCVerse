import { describe, it } from "node:test";
import assert from "node:assert/strict";
import { encode, decode } from "../heal.mjs";

let seed = 3; const rnd = () => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed / 0x7fffffff; };
const data = []; let v = 50;
for (let i = 0; i < 600; i++) { const m = rnd(); if (m < 0.3) {} else if (m < 0.6) v += 1; else if (m < 0.75) v -= 1; else v += Math.round((rnd() - 0.5) * 16); data.push(v); }

describe("ZRW-Heal", () => {
  for (const B of [64, 128]) {
    it(`B=${B}: clean roundtrip`, () => {
      assert.deepEqual(decode(encode(data, B), data.length, B), data);
    });
    it(`B=${B}: repairs any single flipped bit (sampled positions)`, () => {
      const bits = encode(data, B);
      for (let t = 0; t < 12; t++) {
        const b = bits.slice(); b[Math.floor(rnd() * b.length)] ^= 1;
        assert.deepEqual(decode(b, data.length, B), data);
      }
    });
    it(`B=${B}: damaged-beyond-repair blocks come back as null, never wrong values`, () => {
      const bits = encode(data, B);
      const b = bits.slice(); for (let i = 40; i < 40 + 25; i += 5) b[i] ^= 1; // 5 flips in one block
      const out = decode(b, data.length, B);
      assert.equal(out.length, data.length);
      out.forEach((x, i) => { if (x !== null) assert.equal(x, data[i]); });
    });
  }
});
