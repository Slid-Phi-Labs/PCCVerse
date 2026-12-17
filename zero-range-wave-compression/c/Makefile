# ZRW C port. `make` builds the CLI; `make test` runs the JS cross-check and the decoder fuzz test.
CC ?= cc
CFLAGS ?= -O3 -Wall -Wextra
LDFLAGS += -pthread

all: zrw bench

zrw: zrw_cli.c zrw.c zrw.h
	$(CC) $(CFLAGS) -o $@ zrw_cli.c zrw.c $(LDFLAGS)

bench: bench.c zrw.c zrw.h
	$(CC) $(CFLAGS) -o $@ bench.c zrw.c $(LDFLAGS)

fuzz_decode: fuzz_decode.c zrw.c zrw.h
	$(CC) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -o $@ fuzz_decode.c zrw.c $(LDFLAGS)

test: zrw fuzz_decode
	node compat.test.mjs
	./fuzz_decode

clean:
	rm -f zrw bench fuzz_decode

.PHONY: all test clean
