# ZRW C port. `make` builds the CLI; `make test` runs the JS cross-check and the decoder fuzz test.
CC ?= cc
CFLAGS ?= -O3 -Wall -Wextra
LDFLAGS += -pthread

all: zrw bench zrw-heal heal_bench

zrw: zrw_cli.c zrw.c zrw.h
	$(CC) $(CFLAGS) -o $@ zrw_cli.c zrw.c $(LDFLAGS)

bench: bench.c zrw.c zrw.h
	$(CC) $(CFLAGS) -o $@ bench.c zrw.c $(LDFLAGS)

zrw-heal: heal_cli.c heal.c heal.h zrw.c zrw.h
	$(CC) $(CFLAGS) -o $@ heal_cli.c heal.c zrw.c $(LDFLAGS)

heal_bench: heal_bench.c heal.c heal.h zrw.c zrw.h
	$(CC) $(CFLAGS) -o $@ heal_bench.c heal.c zrw.c $(LDFLAGS) -lm

heal_fuzz: heal_fuzz.c heal.c heal.h zrw.c zrw.h
	$(CC) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -o $@ heal_fuzz.c heal.c zrw.c $(LDFLAGS)

fuzz_decode: fuzz_decode.c zrw.c zrw.h
	$(CC) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -o $@ fuzz_decode.c zrw.c $(LDFLAGS)

test: zrw zrw-heal fuzz_decode heal_fuzz
	node compat.test.mjs
	node heal_compat.test.mjs
	./fuzz_decode
	./heal_fuzz

clean:
	rm -f zrw bench fuzz_decode zrw-heal heal_bench heal_fuzz

.PHONY: all test clean
