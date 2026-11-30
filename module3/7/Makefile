CC = gcc
CFLAGS = -D_DEFAULT_SOURCE -std=c11 -Wall -Wextra -Wpedantic -O2

all: server client

server: server.c
	$(CC) $(CFLAGS) -o $@ server.c

client: client.c
	$(CC) $(CFLAGS) -o $@ client.c

clean:
	rm -f server client
