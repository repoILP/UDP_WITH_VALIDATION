CC = gcc
CFLAGS = -Wall -Wextra -Wpedantic -O2 -std=c11

all: server client

server: server.c protocol.c protocol.h
	$(CC) $(CFLAGS) server.c protocol.c -o server

client: client.c protocol.c protocol.h
	$(CC) $(CFLAGS) client.c protocol.c -o client

clean:
	rm -f server client
