# ZRW in C

A C port of Zero Range Wave v5.1 (`../index.mjs`): adaptive Rice k, run escapes and MATCH tokens.
It reads and writes the same stream format as the JavaScript codec.

## Build and use

```sh
make                 # builds ./zrw and ./bench
make test            # JS cross-check (needs node) + decoder fuzz under ASan/UBSan

./zrw c values.i32 out.zrw      # compress little-endian int32 values (exact mode)
./zrw -f c values.i32 out.zrw   # fast mode
./zrw d out.zrw values.i32      # decompress
```

Library: `zrw.h` — `zrw_encode`, `zrw_encode_fast`, `zrw_decode` on `int64_t` arrays.

## Compatibility

- **Exact mode** (`zrw_encode`) produces the same bytes as the JS encoder. `compat.test.mjs`
  checks 53 inputs (zeros, ramps, walks, periodic, jumpy, raw bytes, large values, 40 random
  cases): identical bytes, C decodes JS streams and JS decodes C streams.
- **Fast mode** (`zrw_encode_fast`) writes the same format and is decoded by both decoders.
  On inputs over about 10,900 values it uses a small, cache-sized match index, so its bytes can
  differ from the JS encoder's; compressed size was the same or within 0.03% in our tests.
- As in the JS codec, the first value and any literal value must be non-negative.

## Speed

Single process, 2-core Xeon VM. JS measured in-process on Node 22 on the same files.

| Data | Ratio | JS encode | C exact | C fast | JS decode | C decode |
|---|---|---|---|---|---|---|
| Seattle hourly temps (8,759 values) | 3.95x | 1.7 MB/s | 25 MB/s | 24 MB/s | 13 MB/s | 270 MB/s |
| Noisy random walk (2M values) | 7.36x | 0.9 MB/s | 5 MB/s | 52 MB/s | 27 MB/s | 240 MB/s |
| Random bytes (500k values) | 1.10x | 0.4 MB/s | 8 MB/s | 37 MB/s | 5 MB/s | 170 MB/s |
| Repeated temperature series (350k values) | 79.9x | 2.8 MB/s | 13 MB/s | 53 MB/s | 163 MB/s | 1.4–2.2 GB/s |

Exact mode is held back on large inputs by its match index, which must keep every distinct
4-value key to reproduce the JS encoder's choices; fast mode bounds that index.

The four Rice-k trial encodes run on separate threads for inputs of 65,536 values or more.

## ZRW-Heal in C

`heal.c` / `heal.h` port [`../heal.mjs`](../heal.mjs): independent ZRW blocks behind a stuffed sync
marker, a 4-bit block number and a CRC-16 seeded by block position. The decoder repairs any
single flipped bit per damaged region and returns blocks it cannot repair as missing, never as
wrong values. `zrw_encode_bits` / `zrw_decode_bits` expose the header-less bit layer it builds on.

```sh
./zrw-heal c values.i32 out.zrwh 128     # block size 128
./zrw-heal d out.zrwh values.i32         # missing values are written as 0 and reported
./heal_bench 300                         # flip test, as ../bench_heal.mjs
```

- `heal_compat.test.mjs` checks that C and JS write identical bit streams and give identical
  results (same repairs, same missing blocks) on clean and bit-flipped streams.
- `heal_fuzz` decodes 3,000 damaged and random streams under ASan/UBSan: no crashes, and no
  wrong value is ever returned.
- Speed on 5,000 values with B=128: encode 0.36 ms (JS 4.4 ms). Repairing one flipped bit takes
  1.3 / 3.0 / 7.9 ms at B=64 / 128 / 256 (JS 5 / 14 / 34 ms). The repair is still a brute-force
  search over the damaged region.

`heal_bench 300` (its random series differs slightly from the JS bench, so sizes differ a little):

| B | flips | bits/value | avg bad values | worst | fully recovered |
|---|---|---|---|---|---|
| 64 | 1 | 6.42 | 0 | 0 | 100% |
| 128 | 1 | 6.13 | 0 | 0 | 100% |
| 256 | 1 | 5.98 | 0 | 0 | 100% |
| 64 | 3 | 6.42 | 13.0 | 192 | 88% |
| 128 | 3 | 6.13 | 43.5 | 384 | 81% |
| 256 | 3 | 5.98 | 136.6 | 768 | 68% |
| 64 | 10 | 6.42 | 169.2 | 512 | 13% |
| 128 | 10 | 6.13 | 530.0 | 1152 | 2% |
| 256 | 10 | 5.98 | 1449.7 | 2560 | 0% |
