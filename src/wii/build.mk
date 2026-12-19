# Nintendo Wii homebrew: a DOL built with devkitPPC and libogc. `make wii`
# recurses with the PowerPC compiler, so desktop CC, CFLAGS and SDL never leak in.
DEVKITPRO ?= /opt/devkitpro
# WII_GX=0 keeps the software rasteriser for G's GPU instead of GX.
WII_GX ?= 1
# Debug and software-raster objects differ from release ones, so they get their own trees.
WII_BUILD ?= $(if $(filter 1,$(WII_PROFILE)),build/wii-profile,$(if $(filter 1,$(WII_DEBUG)),build/wii-debug,build/wii))$(if $(filter 0,$(WII_GX)),-soft)
WII_TOOLS := $(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-
# -mrvl predefines __wii__, HW_RVL and GEKKO.
WII_ARCH := -mrvl -mcpu=750 -meabi -mhard-float
# Own sections per static, so wiipout3.ld can move the largest ones to MEM2.
WII_CC := $(WII_TOOLS)gcc $(WII_ARCH) -fdata-sections -isystem $(DEVKITPRO)/libogc/include
ifeq ($(WII_DEBUG),1)
WII_CC += -DWIIPOUT3_DEBUG
endif
ifeq ($(WII_SHOTS),1)
WII_CC += -DWIIPOUT3_SHOTS
endif
ifeq ($(WII_GX),1)
WII_CC += -DWIIPOUT3_GX
endif
ifeq ($(WII_INPUT_LOG),1)
WII_CC += -DWIIPOUT3_INPUT_LOG
endif
# WII_PROFILE=1 logs per-field subsystem times; --wrap keeps the worker's SD reads out of its decode time.
ifeq ($(WII_PROFILE),1)
WII_CC += -DWIIPOUT3_PROFILE -Wl,--wrap=fread
endif
WII_LIBS := -L$(DEVKITPRO)/libogc/lib/wii -lwiiuse -lbte -lfat -lasnd -logc -lm
WII_ELF2DOL := $(DEVKITPRO)/tools/bin/elf2dol
WII_DIST := dist/apps/wiipout3
WII_SDL_CFLAGS := -Isrc/wii/shim

.PHONY: wii wii-dist
wii:
	$(MAKE) CC="$(WII_CC)" AR="$(WII_TOOLS)gcc-ar" BUILD="$(WII_BUILD)" \
	    SDL_CFLAGS="$(WII_SDL_CFLAGS)" SDL_LIBS= MUSIC_CODECS=1 MUSIC_SNDFILE=0 \
	    "$(WII_BUILD)/boot.dol"

$(BUILD)/wii:
	mkdir -p $@

ifeq ($(WII_HOST),1)
$(BUILD)/wii/main.o: src/wii/main.c src/wii/host.h src/wii/input.h src/wii/mem_report.h src/wii/profile.h src/wii/saves.h src/wii/shots.h src/wii/video.h src/wii/audio_out.h src/link_pipe.h include/wipe/link.h include/wipe/machine_g.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/input.o: src/wii/input.c src/wii/input.h include/wipe/link.h include/wipe/pad.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/video.o: src/wii/video.c src/wii/video.h src/wii/gpu_gx.h src/wii/profile.h include/wipe/link.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/gpu_gx.o: src/wii/gpu_gx.c src/wii/gpu_gx.h src/wii/profile.h include/wipe/gpu.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/profile.o: src/wii/profile.c src/wii/profile.h include/wipe/link.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/mem_report.o: src/wii/mem_report.c src/wii/mem_report.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/saves.o: src/wii/saves.c src/wii/saves.h include/wipe/card_image.h include/wipe/file_replace.h include/wipe/link.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/audio_out.o: src/wii/audio_out.c src/wii/audio_out.h src/wii/music_stream.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

WII_WINDOW_OBJS := $(BUILD)/wii/main.o $(BUILD)/wii/host.o $(BUILD)/wii/movie_sound.o $(BUILD)/wii/input.o $(BUILD)/wii/shots.o $(BUILD)/wii/mem_report.o $(BUILD)/wii/saves.o $(BUILD)/wii/video.o $(BUILD)/wii/gpu_gx.o $(BUILD)/wii/audio_out.o $(BUILD)/wii/profile.o $(BUILD)/link_pipe.o \
    $(BUILD)/spu.o $(BUILD)/log.o $(BUILD)/semantic_registry.o $(BUILD)/demo.o

$(BUILD)/wiipout3.elf: $(WII_WINDOW_OBJS) $(WINDOW_G_OBJS) $(GAME_MAIN_LIBS) src/wii/build.mk src/wii/wiipout3.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -T src/wii/wiipout3.ld -Wl,-Map,$@.map -o $@ $(filter %.o,$^) $(call GROUP_LIBS,$(filter %.a,$^)) $(WII_LIBS)

$(BUILD)/boot.dol: $(BUILD)/wiipout3.elf
	$(WII_ELF2DOL) $< $@
endif

# The G-only replay for the endian check: the host core on pthreads, with G's
# objects. Build with WII_HOST=1 and SDL_CFLAGS=-Isrc/wii/shim.
REPLAY_LIBS ?= -lm -pthread
REPLAY_HOST_OBJS := $(BUILD)/wii/host.o $(BUILD)/wii/movie_sound.o $(BUILD)/wii/shots.o $(BUILD)/wii/posix_main.o
$(BUILD)/wii/posix_main.o: src/wii/posix_main.c src/wii/host.h src/wii/shots.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/wii/shots.o: src/wii/shots.c src/wii/shots.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/wii/movie_sound.o: src/wii/movie_sound.c src/wii/movie_sound.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/wii/host.o: src/wii/host.c src/wii/host.h src/wii/movie_sound.h src/wii/profile.h src/link_pipe.h include/wipe/link.h include/wipe/machine_g.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

.PHONY: wiipout3-replay
wiipout3-replay: $(BUILD)/wiipout3-replay
$(BUILD)/wiipout3-replay: $(REPLAY_HOST_OBJS) $(WINDOW_G_OBJS) $(GAME_MAIN_LIBS) $(BUILD)/link_pipe.o $(BUILD)/spu.o $(BUILD)/log.o $(BUILD)/semantic_registry.o $(BUILD)/demo.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(REPLAY_HOST_OBJS) $(WINDOW_G_OBJS) $(BUILD)/link_pipe.o $(BUILD)/spu.o $(BUILD)/log.o $(BUILD)/semantic_registry.o $(BUILD)/demo.o $(call GROUP_LIBS,$(GAME_MAIN_LIBS)) $(REPLAY_LIBS)

wii-dist: wii packaging/wii/meta.xml packaging/wii/icon.png LICENSE
	mkdir -p $(WII_DIST)
	cp $(WII_BUILD)/boot.dol packaging/wii/meta.xml packaging/wii/icon.png LICENSE $(WII_DIST)/
