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
# WII_SAFE_AREA=N sets the black border on each side to N percent.
ifneq ($(WII_SAFE_AREA),)
WII_CC += -DWII_SAFE_AREA=$(WII_SAFE_AREA)
endif
# WII_PROFILE=1 logs per-field subsystem times; --wrap times the SD card apart from the worker's decoding.
ifeq ($(WII_PROFILE),1)
WII_CC += -DWIIPOUT3_PROFILE -Wl,--wrap=fread,--wrap=__io_wiisd
# WII_SD_DELAY_US=N adds N us to each SD access, because Dolphin's SD card is faster than a real one.
ifneq ($(WII_SD_DELAY_US),)
WII_CC += -DWIIPOUT3_SD_DELAY_US=$(WII_SD_DELAY_US)
endif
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
$(BUILD)/wii/main.o: src/wii/main.c src/wii/evil.h src/wii/host.h src/wii/input.h src/wii/mem_report.h src/wii/profile.h src/wii/saves.h src/wii/shots.h src/wii/video.h src/wii/audio_out.h src/wii/gpu_gx.h src/wii/scene_view.h include/wipe/link.h include/wipe/machine_g.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/evil.o: src/wii/evil.c src/wii/evil.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/input.o: src/wii/input.c src/wii/input.h include/wipe/link.h include/wipe/pad.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/video.o: src/wii/video.c src/wii/video.h src/wii/gpu_gx.h src/wii/mem2.h src/wii/menu_text.h src/wii/profile.h include/wipe/gpu.h include/wipe/link.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/menu_text.o: src/wii/menu_text.c src/wii/menu_text.h src/wii/mem2.h include/wipe/link.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/gpu_gx.o: src/wii/gpu_gx.c src/wii/gpu_gx.h src/wii/profile.h include/wipe/gpu.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/profile.o: src/wii/profile.c src/wii/profile.h include/wipe/link.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/mem_report.o: src/wii/mem_report.c src/wii/mem_report.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/saves.o: src/wii/saves.c src/wii/saves.h src/wii/file_writer.h include/wipe/card_image.h include/wipe/file_replace.h include/wipe/link.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/file_writer.o: src/wii/file_writer.c src/wii/file_writer.h src/wii/profile.h include/wipe/card_image.h include/wipe/file_replace.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(SDL_CFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/audio_out.o: src/wii/audio_out.c src/wii/audio_out.h src/wii/music_stream.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/wii/mem2.o: src/wii/mem2.c src/wii/mem2.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

# Only the GX build draws G's scenes; the software rasteriser shows G's own pictures.
ifeq ($(WII_GX),1)
WII_SCENE_OBJS := $(BUILD)/wii/scene_view.o $(BUILD)/scene/scene.o $(BUILD)/classic/classic_present.o $(CLASSIC_DRAW_OBJS)
endif
# The scene copy is several MB, so its own allocations go to MEM2.
$(BUILD)/scene/scene.o: CPPFLAGS += -DWIIPOUT3_MEM2_HEAP -include src/wii/mem2.h
# Its packet tags change storage order on purpose.
$(BUILD)/scene/scene.o: CFLAGS += -Wno-scalar-storage-order
$(BUILD)/wii/scene_view.o: src/wii/scene_view.c src/wii/scene_view.h src/wii/gpu_gx.h src/scene/scene.h src/classic/classic_present.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

WII_WINDOW_OBJS := $(BUILD)/wii/main.o $(BUILD)/wii/evil.o $(BUILD)/wii/host.o $(BUILD)/wii/movie_sound.o $(BUILD)/wii/input.o $(BUILD)/wii/shots.o $(BUILD)/wii/mem_report.o $(BUILD)/wii/saves.o $(BUILD)/wii/file_writer.o $(BUILD)/wii/video.o $(BUILD)/wii/menu_text.o $(BUILD)/wii/gpu_gx.o $(BUILD)/wii/audio_out.o $(BUILD)/wii/profile.o $(BUILD)/wii/handoff.o $(BUILD)/wii/mem2.o $(WII_SCENE_OBJS) \
    $(BUILD)/spu.o $(BUILD)/log.o $(BUILD)/semantic_registry.o $(BUILD)/demo.o

$(BUILD)/wiipout3.elf: $(WII_WINDOW_OBJS) $(WINDOW_G_OBJS) $(GAME_MAIN_LIBS) src/wii/build.mk src/wii/wiipout3.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -T src/wii/wiipout3.ld -Wl,-Map,$@.map -o $@ $(filter %.o,$^) $(call GROUP_LIBS,$(filter %.a,$^)) $(WII_LIBS)

$(BUILD)/boot.dol: $(BUILD)/wiipout3.elf
	$(WII_ELF2DOL) $< $@
endif

# The G-only replay for the endian check: the host core on pthreads, with G's
# objects. Build with WII_HOST=1 and SDL_CFLAGS=-Isrc/wii/shim.
REPLAY_LIBS ?= -lm -pthread
REPLAY_HOST_OBJS := $(BUILD)/wii/host.o $(BUILD)/wii/handoff.o $(BUILD)/wii/movie_sound.o $(BUILD)/wii/shots.o $(BUILD)/wii/posix_main.o
$(BUILD)/wii/posix_main.o: src/wii/posix_main.c src/wii/host.h src/wii/shots.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/wii/shots.o: src/wii/shots.c src/wii/shots.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/wii/movie_sound.o: src/wii/movie_sound.c src/wii/movie_sound.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/wii/handoff.o: src/wii/handoff.c src/wii/handoff.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(SDL_CFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/wii/host.o: src/wii/host.c src/wii/host.h src/wii/movie_sound.h src/wii/profile.h src/wii/handoff.h include/wipe/link.h include/wipe/machine_g.h | $(BUILD)/wii
	$(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

.PHONY: wiipout3-replay
wiipout3-replay: $(BUILD)/wiipout3-replay
$(BUILD)/wiipout3-replay: $(REPLAY_HOST_OBJS) $(WINDOW_G_OBJS) $(GAME_MAIN_LIBS) $(BUILD)/spu.o $(BUILD)/log.o $(BUILD)/semantic_registry.o $(BUILD)/demo.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(REPLAY_HOST_OBJS) $(WINDOW_G_OBJS) $(BUILD)/spu.o $(BUILD)/log.o $(BUILD)/semantic_registry.o $(BUILD)/demo.o $(call GROUP_LIBS,$(GAME_MAIN_LIBS)) $(REPLAY_LIBS)

wii-dist: wii packaging/wii/meta.xml packaging/wii/icon.png LICENSE
	mkdir -p $(WII_DIST)
	cp $(WII_BUILD)/boot.dol packaging/wii/meta.xml packaging/wii/icon.png LICENSE $(WII_DIST)/
