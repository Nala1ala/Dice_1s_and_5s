CC = gcc
CFLAGS = -Wall -Wextra

.PHONY: all clean

all: server

server: server.c server_structs.c handlers.c helper_funcs.c
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -f server