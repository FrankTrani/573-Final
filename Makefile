CC ?= cc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra -Wpedantic
LDLIBS ?= -lglfw -lGLU -lGL -lm

.PHONY: all clean
all: bigfoot

bigfoot: bigfoot.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

clean:
	rm -f bigfoot
