CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror -I../src

.PHONY: host-test clean

host-test: host_test
	./host_test

host_test: host_test.c ../src/config.c ../src/bdmute.h
	$(CC) $(CFLAGS) -o $@ host_test.c ../src/config.c -lpthread

clean:
	rm -f host_test
