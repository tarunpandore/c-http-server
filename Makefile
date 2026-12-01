CC ?= gcc
CFLAGS ?= -Wall -Wextra -Werror -O2 -pthread

all: server

server: src/server.c
	$(CC) $(CFLAGS) -o server src/server.c

clean:
	rm -f server
