# C ports

C versions of Slid Phi Labs codecs that were written in JavaScript or Python. Each port is checked
against its original: same output bytes, and each side decodes the other's output. Each one is
also fuzzed under ASan/UBSan.

| Port | Original | Status |
|---|---|---|
| [blackjack/](blackjack/) | `ceedot-rock/blackjack-compression` `index.js` v1.5.1 | byte-identical, 106 cross-checks |
| [trustream/](trustream/) | [`../trustream/trustream.py`](../trustream/trustream.py) | byte-identical, 52 cross-checks |
| [`../zero-range-wave-compression/c/`](../zero-range-wave-compression/c/) | ZRW `index.mjs` and `heal.mjs` | byte-identical (separate PR) |

## Not ported, and why

- **shard-zip and shard-tsdb (Blackjack V2):** the JS codec does not round-trip on most integer
  data. In a 20-run test it failed every time on random walks with ±40 steps and on random values
  up to 2,500, 9,000 and 1,000,000. It works on ±1 walks, on bytes and on values large enough to
  take its raw path. Blackjack v4 (ported above) replaces it.
- **TRU8 rANS coder (`zero-range-wave-compression/tru8-drive/tru8.py`):** it raises an error on
  its first `encode` call (a NumPy shape mismatch building the cumulative table), so there is no
  working behavior to reproduce. The rest of TRU8's public `core.py` is demo size arithmetic
  without a decoder; the production residual is a licensed stub.
- **Already native:** cm3/cm4, true8b, TNSSRC's core and the Mosaic engine are C; PCCX and pulsar
  are Rust.
