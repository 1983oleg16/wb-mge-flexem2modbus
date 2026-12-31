# Host unit test for flexem_frame (Phase 2).
# Not wired into the stock `make unittests` yet; that happens in Phase 5.
# Builds and runs on the host with gcc/cc.

CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2

flexem_frame_test: flexem_frame_test.c ../flexem_frame.c
	$(CC) $(CFLAGS) -I.. -o $@ flexem_frame_test.c ../flexem_frame.c

test: flexem_frame_test
	./flexem_frame_test

clean:
	rm -f flexem_frame_test

.PHONY: test clean
