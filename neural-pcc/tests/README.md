# neural-pcc C tests

Source of truth is the `.c` files here plus `../Makefile`
(`test` target builds test_npcc, test_riser, test_lzm2, test_strand).
On this Windows host there is no make/gcc on PATH by default; the
checked-in `.exe` files were built with zig cc, e.g.:

```powershell
zig cc -std=c11 -O2 -o tests/test_strand.exe tests/test_strand.c src/tnssrc.c src/strand.c src/bwt.c src/parse_rep4.c src/lzm2.c
.\tests\test_strand.exe
```

Rebuild after any `src/` change instead of trusting the committed
binaries. Rust-side tests live in `../strand` (`cargo test`).
