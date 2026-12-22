# Spike build. `make test` runs the host logic tests, `make cc370` builds the
# allocator with cc370 and prints sizes (see RESULT.md for how they are read).
CC      ?= gcc
CFLAGS  ?= -std=gnu99 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined
SRCS     = ffsalloc.c ffsbal.c ffscg.c ffsmkfs.c

test: ffstest ffstest_small
	./ffstest
	./ffstest_small > raw/host-small.txt
	tail -1 raw/host-small.txt

ffstest: ffstest.c $(SRCS) ffs.h
	$(CC) $(CFLAGS) -o $@ ffstest.c $(SRCS)

ffstest_small: ffstest.c $(SRCS) ffs.h
	$(CC) $(CFLAGS) -DFFS_SMALL -o $@ ffstest.c $(SRCS)

clean:
	rm -f ffstest ffstest_small *.o
