CC ?= cc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra -Wpedantic
ifeq ($(OS),Windows_NT)
EXE := .exe
LDLIBS ?= -lglfw3 -lglu32 -lopengl32 -lgdi32 -ljpeg -lm
else
LDLIBS ?= -lglfw -lGLU -lGL -ljpeg -lm
endif

.PHONY: all clean
all: bigfoot$(EXE)

bigfoot$(EXE): bigfoot.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

clean:
	rm -f bigfoot$(EXE)
