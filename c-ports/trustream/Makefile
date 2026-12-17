# TRUSTREAM C port. `make test` cross-checks against ../../trustream/trustream.py and fuzzes the decoder.
CC ?= cc
CFLAGS ?= -O3 -Wall -Wextra
all: trustream bench
trustream: tscli.c trustream.c trustream.h
	$(CC) $(CFLAGS) -o $@ tscli.c trustream.c
bench: bench.c trustream.c trustream.h
	$(CC) $(CFLAGS) -o $@ bench.c trustream.c
fuzz_decode: fuzz_decode.c trustream.c trustream.h
	$(CC) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -o $@ fuzz_decode.c trustream.c
test: trustream fuzz_decode
	python3 compat_test.py
	./fuzz_decode
clean:
	rm -f trustream bench fuzz_decode
.PHONY: all test clean
