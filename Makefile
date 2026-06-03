CC ?= gcc
CFLAGS ?= -Wall -Wextra -g -O0
CFLAGS += $(shell pkg-config --cflags sdl2 gl)
LDFLAGS += $(shell pkg-config --libs sdl2 gl) -lm

SDK_OBJS = \
    sdk/impl/kamui2.o \
    sdk/impl/pvr_texture.o \
    sdk/impl/ahf_archive.o \
    sdk/impl/shinobi.o \
    sdk/impl/audio64.o \
    sdk/impl/sofdec.o \
    sdk/impl/sg_mwa.o \
    sdk/impl/sh4_runtime.o

SRC_OBJS = \
    src/main.o \
    src/game_init.o \
    src/game_main.o \
    src/game_state.o \
    src/ahf_manager.o \
    src/ahf_fileio.o

.PHONY: all clean

all: headhunter

headhunter: $(SDK_OBJS) $(SRC_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

sdk/impl/%.o: sdk/impl/%.c
	$(CC) $(CFLAGS) -Isdk/include -c -o $@ $<

src/%.o: src/%.c
	$(CC) $(CFLAGS) -Isdk/include -c -o $@ $<

clean:
	rm -f headhunter $(SDK_OBJS) $(SRC_OBJS)
