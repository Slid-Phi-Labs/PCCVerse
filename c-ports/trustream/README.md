# TRUSTREAM in C

A C port of [`../../trustream/trustream.py`](../../trustream/trustream.py). Same frame format
(`[tag:1][tile_len:u16 LE][payload]`, 4 KiB tiles, ZERO → MATH → PHRASE (reserved) → STORE) and
the same streams, byte for byte. Same license as the reference: AGPL-3.0-or-later or a written
commercial grant.

```sh
make && make test
./trustream c input.bin out.ts
./trustream d out.ts restored.bin
```

`compat_test.py` checks 52 inputs: identical streams from Python and C, and each side decodes the
other's. `fuzz_decode` runs 30,000 random and bit-flipped streams under ASan/UBSan with no crashes.
Like the reference, the decoder refuses truncated streams, unknown tags and PHRASE tiles.

Speed on an 8 MB mix (4 MB zeros, 2 MB ramps, 2 MB Python source; packs to 2.01 MB): Python
72 MB/s encode, 64 MB/s decode; C 2.9 GB/s encode, 2.7 GB/s decode, on the same 2-core Xeon VM.
