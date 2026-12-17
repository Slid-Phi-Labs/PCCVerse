# Blackjack v4 C port. `make` builds the CLI; `make test` runs the JS cross-check and the decoder fuzz test.
# The cross-check needs the JS library: set BLACKJACK_JS=/path/to/blackjack-compression/index.js
CC ?= cc
CFLAGS ?= -O3 -Wall -Wextra

all: bj bench

bj: bjcli.c blackjack.c blackjack.h
	$(CC) $(CFLAGS) -o $@ bjcli.c blackjack.c -lm

bench: bench.c blackjack.c blackjack.h
	$(CC) $(CFLAGS) -o $@ bench.c blackjack.c -lm

fuzz_decode: fuzz_decode.c blackjack.c blackjack.h
	$(CC) -O1 -g -DBJ_SET_MAX=64 -fsanitize=address,undefined -fno-sanitize-recover=all -o $@ fuzz_decode.c blackjack.c -lm

test: bj fuzz_decode
	node compat.test.mjs
	./fuzz_decode

clean:
	rm -f bj bench fuzz_decode

.PHONY: all test clean
