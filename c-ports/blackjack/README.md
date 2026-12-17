# Blackjack v4 in C

A C port of [blackjack-compression](https://github.com/ceedot-rock/blackjack-compression) `index.js`
(v1.5.1). Same four entry points, same stream formats. GNU GPLv3, like the JS library.

| C | JS | What it does |
|---|---|---|
| `bj_compress` / `bj_decompress` | `compress` / `decompress` | integer series |
| `bj_compress_bytes` / `bj_decompress_bytes` | `compressBytes` / `decompressBytes` | bytes via +255 deltas |
| `bj_compress_file_v3` / `bj_decompress_file_v3` | `compressFileV3` / `decompressFileV3` | LZ77 + four Blackjack streams |
| `bj_compress_set` / `bj_decompress_set` | `compressSet` / `decompressSet` | sets of unique integers (combinadic rank) |

```sh
make && make test          # test needs BLACKJACK_JS=/path/to/blackjack-compression/index.js
./bj ints  c values.i32 out.bj      # little-endian int32 in
./bj file  c input.bin  out.bjc
./bj file  d out.bjc    restored.bin
```

## Compatibility

`compat.test.mjs` checks 106 cases across all four APIs: the C encoder writes the same bytes as
the JS encoder, C decodes JS output, and JS decodes C output. `fuzz_decode` runs 30,000 random and
bit-flipped streams through the three decoders under ASan/UBSan with no crashes.

To stay byte-identical, the port copies the JS Fibonacci table exactly. Its entries 75–79 are not
true Fibonacci numbers; both JS sides use them, so streams still round-trip.

## Where the C port differs from the JS library

- **Negative literal values:** the JS encoder silently writes them as 0 and loses them
  (`[0, -100000]` comes back as `[0, 0]`). The C encoder returns an error instead. Negative values
  reached through small steps (`[0, -5]`) work in both.
- **Literal values of 2,147,483,647 (2^31 − 1) and above:** the JS decoder reads Elias-omega codes
  with 32-bit shifts, so it decodes these wrongly (`[5, 3000000000]` comes back as
  `[5, -1294967296]`). The C decoder decodes them correctly.
- **Sets:** decoding takes roughly cubic time in the set size, in both versions. The C port caps
  sets at 1,024 values (about 15 s to decode; 512 values take about 2 s). The JS decoder also
  cannot return set values above 10^15: its search is capped there. On a set containing
  9,007,199,254,740,000 it did not finish within a minute.
- **Damaged streams:** like JS, the decoder stops and returns what it decoded so far. It refuses
  headers that declare far more bits than the buffer holds, where JS would read zeros.

## Speed

Same files, in-process, 2-core Xeon VM; JS on Node 22.

| Data | Ratio | JS encode | C encode | JS decode | C decode |
|---|---|---|---|---|---|
| Noisy random walk, 2M int32 values | 8.55x | 3.8 MB/s | 35 MB/s | 22 MB/s | 278 MB/s |
| Seattle hourly temps, 8,759 values | 5.21x | 2.6 MB/s | 34 MB/s | 11 MB/s | 194 MB/s |
| 4 MB of Python source, file mode | 2.44x | 1.0 MB/s | 8.1 MB/s | 7.1 MB/s | 72 MB/s |
