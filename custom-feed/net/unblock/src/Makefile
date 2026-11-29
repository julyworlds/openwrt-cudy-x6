CFLAGS ?= -Os
override CFLAGS += -Wall -Wextra -std=gnu99

OBJS = unblockd.o json_extract.o probe.o detect.o

all: unblockd

unblockd: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

%.o: %.c *.h
	$(CC) $(CFLAGS) -c -o $@ $<

tests/test_unblock: tests/test_unblock.c json_extract.c probe.c detect.c *.h
	$(CC) $(CFLAGS) -o $@ tests/test_unblock.c json_extract.c probe.c detect.c

test: tests/test_unblock
	./tests/test_unblock

clean:
	rm -f unblockd *.o tests/test_unblock

.PHONY: all test clean
