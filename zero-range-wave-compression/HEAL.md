# ZRW-Heal: self-repairing Zero Range Wave

Plain ZRW gets its size by predicting each value from the ones before it, so one
flipped bit corrupts every value after it. ZRW-Heal keeps nearly all of ZRW's size
and repairs single-bit errors.

## How it works

1. Data is split into blocks of `B` values. Each block is encoded with ZRW on its own.
2. Each block starts with a sync marker (`0111111110`). Payload bits are stuffed
   (a 0 after every run of seven 1s), so the marker never appears inside a block.
3. A 4-bit block number and a CRC-16 follow the marker. The CRC is seeded with the
   absolute block number, so it checks both the payload and where the block belongs.
4. On decode, any block that fails its CRC is repaired by trying each single-bit flip
   in that region, including the marker before it, until every block re-verifies.
5. A block that can't be repaired comes back as `null` values. It never comes back as
   wrong values, and its neighbours are unaffected.

```js
import { encode, decode } from './heal.mjs';
const bits = encode(values, 128);           // array of 0/1
const out  = decode(bits, values.length, 128);
```

## Results

`node bench_heal.mjs 100` (synthetic sensor-style series, 5,000 values):

| codec | flips | bits/value | clean roundtrip | avg bad values | worst | fully recovered |
|---|---|---|---|---|---|---|
| ZRW | 1 | 5.96 | true | 2130.7 | 5000 | 0% |
| ZRW-Heal B=64 | 1 | 6.55 | true | 0.0 | 0 | 100% |
| ZRW-Heal B=128 | 1 | 6.27 | true | 0.0 | 0 | 100% |
| ZRW-Heal B=256 | 1 | 6.11 | true | 0.0 | 0 | 100% |
| ZRW | 3 | 5.96 | true | 3760.5 | 5000 | 0% |
| ZRW-Heal B=64 | 3 | 6.55 | true | 12.8 | 128 | 88% |
| ZRW-Heal B=128 | 3 | 6.27 | true | 39.7 | 384 | 80% |
| ZRW-Heal B=256 | 3 | 6.11 | true | 160.1 | 768 | 64% |
| ZRW | 10 | 5.96 | true | 4581.5 | 5000 | 0% |
| ZRW-Heal B=64 | 10 | 6.55 | true | 157.4 | 512 | 18% |
| ZRW-Heal B=128 | 10 | 6.27 | true | 517.2 | 1024 | 1% |
| ZRW-Heal B=256 | 10 | 6.11 | true | 1390.2 | 2304 | 0% |

`B=128` is the default suggestion: about 5% larger than plain ZRW, and every
single-bit error is repaired.

## Limits

- Repair is brute force over the damaged region, so decoding damaged data is much
  slower than decoding clean data. Clean data decodes at normal speed.
- Two errors in the same block can't be repaired; that block is lost (as `null`).
- So far it's been measured only on the synthetic series above, not on real corpora.
