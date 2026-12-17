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
