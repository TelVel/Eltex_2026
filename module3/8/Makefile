CC = gcc
CFLAGS = -D_DEFAULT_SOURCE -std=c11 -Wall -Wextra -Wpedantic -O2

all: raw

raw: raw.c
	$(CC) $(CFLAGS) -o $@ raw.c

clean:
	rm -f raw
