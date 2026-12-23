# Native game entry (retail main 80116128) and staged boot captures.
# WII_HOST: the Wii source set and stubs (also set by WII_HOST=1 for the native replay tool).
ifneq ($(findstring powerpc-eabi,$(CC)),)
WII_HOST := 1
endif
ifeq ($(WII_HOST),1)
# G has no disc import on the Wii or in the replay tool (machine_main.c).
GAME_GRAPHICS_CFLAGS += -DSHIP_WII_HOST
endif
GAME_MAIN_UNITS := game_main game_state game_frontend game_frontend_draw game_frontend_input game_race game_race_loop game_race_menu game_race_physics game_race_draw game_race_trails game_music game_movie nfe_cards executable_data port_settings settings_game cheats
GAME_MAIN_UNITS += time_trial race_entry recording_browser cdda music_playlist music_decode
ifeq ($(findstring emcc,$(CC)),)
GAME_MAIN_UNITS += music_source
MUSIC_SOURCE_SRCS := src/game/music_source.c
endif
GAME_MAIN_HEADERS := src/game/game_main.h src/game/game_state.h src/game/game_race.h src/game/game_race_menu.h src/game/nfe_runtime.h src/game/nfe_cards.h src/game/executable_data.h src/game/cpu_profile.h src/game/race_entry.h src/psyz/card.h $(GAME_LOADING_HEADERS)
ifeq ($(WII_HOST),1)
GAME_MAIN_UNITS := $(filter-out music_decode music_source,$(GAME_MAIN_UNITS))
endif
GAME_MAIN_OBJS := $(addprefix $(BUILD)/game/game-main/,$(addsuffix .o,$(GAME_MAIN_UNITS)))
GAME_MUSIC_OBJS := $(addprefix $(BUILD)/game/game-main/,music_playlist.o music_decode.o music_source.o)
$(GAME_MUSIC_OBJS): GAME_UNIT_CFLAGS += $(SDL_CFLAGS)
$(BUILD)/game/game-main/music_decode.o: GAME_UNIT_CFLAGS += $(MUSIC_CPPFLAGS) $(MUSIC_DECODER_CFLAGS)
$(GAME_MAIN_OBJS): $(BUILD)/game/game-main/%.o: src/game/%.c $(GAME_MAIN_HEADERS) src/game/game_main.mk Makefile
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) -Ithird_party $(GAME_UNIT_CFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<
$(BUILD)/game/game-main/music_decode.o: $(MUSIC_CONFIG)
ifeq ($(WII_HOST),1)
# The Wii's FLAC music: a worker thread decodes; the folders are read from the SD card.
GAME_MAIN_OBJS += $(BUILD)/game/game-main/wii_music_stream.o $(BUILD)/game/game-main/wii_music_files.o
$(BUILD)/game/game-main/wii_music_stream.o: src/wii/music_stream.c src/wii/music_stream.h src/game/music_decode.h third_party/dr_flac.h $(MUSIC_CONFIG) src/game/game_main.mk Makefile
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) -Ithird_party $(SDL_CFLAGS) $(MUSIC_CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<
$(BUILD)/game/game-main/wii_music_files.o: src/wii/music_files.c src/game/music_source.h src/game/music_decode.h $(GAME_MAIN_HEADERS) src/game/game_main.mk Makefile
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) -Ithird_party $(SDL_CFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<
endif
$(BUILD)/game/game-main.a: $(GAME_MAIN_OBJS)
	rm -f $@
	$(AR) rcs $@ $^
all: $(BUILD)/game/game-main.a
-include $(GAME_MAIN_OBJS:.o=.d)

GAME_MAIN_LIBS := $(BUILD)/game/game-main.a $(LOADING_TEST_LIBS) $(MODEL_INSTANCE_LIBS) $(BUILD)/game/billboards.a $(BUILD)/game/event-scene-step.a $(EVENT_LIFECYCLE_LIBS) $(BUILD)/game/effect-construction.a $(BUILD)/game/game-movie-core.a $(BUILD)/game/vlc.a
GAME_MAIN_HOST := src/spu.c src/log.c $(MUSIC_FLAC_SRC)
GAME_MAIN_RASTER := src/game/raster_worker.c
ifeq ($(WII_HOST),1)
# One Wii core: the raster workers are a no-op stub (WP3-12).
GAME_MAIN_RASTER := src/wii/raster_worker_stub.c
endif

MUSIC_TEST_SRCS := tests/music.c src/game/music_playlist.c src/game/music_decode.c src/game/cdda.c src/log.c $(MUSIC_FLAC_SRC) $(MUSIC_SOURCE_SRCS)
MUSIC_TEST_HEADERS := src/game/music_playlist.h src/game/music_decode.h src/game/music_source.h src/game/cdda.h include/wipe/log.h
ifeq ($(MUSIC_CODECS),1)
MUSIC_TEST_HEADERS += third_party/dr_flac.h
endif
$(BUILD)/game/check-music: $(MUSIC_TEST_SRCS) $(MUSIC_TEST_HEADERS) $(MUSIC_CONFIG) src/game/game_main.mk
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) -Ithird_party $(SDL_CFLAGS) $(MUSIC_CPPFLAGS) $(MUSIC_DECODER_CFLAGS) \
	    $(CFLAGS) $(LDFLAGS) -o $@ $(MUSIC_TEST_SRCS) $(SDL_LIBS) $(MUSIC_DECODER_LIBS) -lm
.PHONY: check-music
check-music: $(BUILD)/game/check-music
	$<
game-checks: check-music

.PHONY: check-raster-worker
$(BUILD)/game/check-raster-worker: tests/raster_worker.c src/game/raster_worker.c src/game/raster_worker.h src/gpu.c include/wipe/gpu.h
	mkdir -p $(dir $@)
	$(CC) $(WARN) $(CPPFLAGS) -Isrc/game $(CFLAGS) $(LDFLAGS) -pthread -o $@ tests/raster_worker.c src/game/raster_worker.c src/gpu.c
check-raster-worker: $(BUILD)/game/check-raster-worker
	SHIP3OUT_RASTER_THREADS=1 $< 1
	SHIP3OUT_RASTER_THREADS=2 $< 2
	SHIP3OUT_RASTER_THREADS=4 $< 4
	SHIP3OUT_RASTER_THREADS=8 $< 8
	SHIP3OUT_RASTER_THREADS=16 $< 16
	env -u SHIP3OUT_RASTER_THREADS $< auto
game-checks: check-raster-worker

$(BUILD)/game/game-movie-core.a: $(BUILD)/game/game-main/mdec.o $(BUILD)/game/game-main/str.o
	rm -f $@
	$(AR) rcs $@ $^
$(BUILD)/game/game-main/mdec.o: src/game/mdec.c src/game/mdec.h Makefile src/game/game_main.mk
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) $(CFLAGS) -c -o $@ $<
$(BUILD)/game/game-main/str.o: src/game/str.c src/game/str.h src/game/cd.h Makefile src/game/game_main.mk
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) $(CFLAGS) -c -o $@ $<

# Standalone native-width machine. No guest linker script.
.PHONY: machine-g
machine-g: $(BUILD)/ship3out-machine-g

$(BUILD)/ship3out-machine-g: $(GAME_MAIN_RASTER) src/game/raster_worker.h
$(BUILD)/ship3out-machine-g: src/game/machine_main.c src/game/machine_process.c src/game/game_stack.c src/game/semantic_native.c src/semantic_registry.c $(GAME_MAIN_LIBS) $(GAME_MAIN_HEADERS) $(GAME_MAIN_HOST) include/wipe/semantic.h include/wipe/semantic_fields.h include/wipe/semantic_pools.h include/wipe/dev.h include/wipe/link.h include/wipe/machine_g.h include/wipe/platform.h src/game/game_stack.h src/game/semantic_native.h src/game/game_main.mk Makefile
$(BUILD)/ship3out-machine-g: $(BUILD)/demo.o $(DISC_IMAGE_OBJS) $(BUILD)/config.o
	$(CC) $(GAME_GRAPHICS_CFLAGS) $(SDL_CFLAGS) -Ithird_party $(CFLAGS) $(LDFLAGS) -pthread -o $@ src/game/machine_main.c $(GAME_MAIN_RASTER) src/game/machine_process.c src/game/game_stack.c src/game/semantic_native.c src/semantic_registry.c $(call GROUP_LIBS,$(GAME_MAIN_LIBS)) $(GAME_MAIN_HOST) $(BUILD)/demo.o $(DISC_IMAGE_OBJS) $(TEST_ASSETS_LINK) $(DISC_FLAC_LIBS) $(MUSIC_DECODER_LIBS) -lm

# G as a thread of the window: the same sources, compiled as G, without the
# process main. The window's own log, registry and SPU objects serve both.
WINDOW_G_SRCS := src/game/machine_main.c src/game/game_stack.c src/game/semantic_native.c $(MUSIC_FLAC_SRC)
WINDOW_G_SRCS += $(GAME_MAIN_RASTER)
ifneq ($(findstring emcc,$(CC)),)
WINDOW_G_SRCS += src/web/asset.c
endif
WINDOW_G_OBJS := $(patsubst src/%.c,$(BUILD)/window-g/%.o,$(WINDOW_G_SRCS))
$(WINDOW_G_OBJS): $(BUILD)/window-g/%.o: src/%.c $(GAME_MAIN_HEADERS) src/game/game_main.mk Makefile
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) $(SDL_CFLAGS) -Ithird_party $(CFLAGS) -MMD -MP -c -o $@ $<
-include $(WINDOW_G_OBJS:.o=.d)
$(BUILD)/ship3out: $(WINDOW_G_OBJS) $(GAME_MAIN_LIBS)

# Floating-point parity: every target must print the x86-64 build's digest.
# Each unit includes one game source to drive its static helpers.
FP_PARITY_UNITS := 0 1 2 3 4 5 6
FP_PARITY_OBJS := $(FP_PARITY_UNITS:%=$(BUILD)/game/fp-parity-units/unit%.o)
$(FP_PARITY_OBJS): $(BUILD)/game/fp-parity-units/unit%.o: tests/fp_parity.c $(GAME_MAIN_HEADERS) src/game/game_main.mk Makefile
	mkdir -p $(dir $@)
	$(CC) $(GAME_GRAPHICS_CFLAGS) -Ithird_party $(CFLAGS) -DFP_PARITY_UNIT=$* -MMD -MP -c -o $@ $<
-include $(FP_PARITY_OBJS:.o=.d)
$(BUILD)/game/fp-parity: $(FP_PARITY_OBJS) $(GAME_MAIN_LIBS) src/spu.c
	$(CC) $(GAME_GRAPHICS_CFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(FP_PARITY_OBJS) \
	    $(call GROUP_LIBS,$(GAME_MAIN_LIBS)) src/spu.c -lm
.PHONY: fp-parity
fp-parity: $(BUILD)/game/fp-parity
	$<

.PHONY: check-game-stack
$(BUILD)/game/check-game-stack: tests/game_stack.c src/game/game_stack.c src/game/game_stack.h src/game/ship_abort.h | $(BUILD)/game
	$(CC) $(WARN) -Isrc/game $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.c,$^)
check-game-stack: $(BUILD)/game/check-game-stack
	$<
game-checks: check-game-stack

# Both sides play race1.dmo's frontend presses through the same reader.
GAME_BOOT_STAGES := boot startup frontend pages assets init poll draw entry idle start speed class track team grid trails begin scene prepare restart input ships progress finish post effects world view projection worlddraw hud shipdraw shadows trailupdate viewobjects vieweffects traildraw viewtail viewflush
GAME_BOOT_SPLIT_STAGES := split split-eliminator split-legacy
GAME_BOOT_CHECKS := $(BUILD)/game/check-game-boot $(BUILD)/game/check-game-boot-sanitize
# The last retail checkpoint is viewflush. Instrument submission, presentation
# and the race loop for the full-frame native/sanitized comparison beyond it.
GAME_BOOT_PRESENT := src/game/game_race_loop.c src/game/frame_draw.c src/game/frame_submit.c src/game/frame_present.c
$(BUILD)/game/check-game-boot-sanitize: GAME_BOOT_EXTRA := -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer $(GAME_BOOT_PRESENT)
$(GAME_BOOT_CHECKS): tests/game_boot.c tests/frontend_cards.inc tests/frontend_music.inc tests/frontend_movies.inc tests/frontend_split.inc $(GAME_MAIN_LIBS) $(GAME_MAIN_HEADERS) $(GAME_MAIN_HOST) src/demo.c include/wipe/race_action_pad.h src/game/game_main.mk Makefile $(DISC_IMAGE_OBJS) $(BUILD)/config.o
	$(CC) $(GAME_GRAPHICS_CFLAGS) $(SDL_CFLAGS) -Ithird_party $(CFLAGS) $(LDFLAGS) -o $@ $< $(GAME_BOOT_EXTRA) $(call GROUP_LIBS,$(GAME_MAIN_LIBS)) $(GAME_MAIN_HOST) src/demo.c $(DISC_IMAGE_OBJS) $(TEST_ASSETS_LINK) $(DISC_FLAC_LIBS) $(MUSIC_DECODER_LIBS) -lm
$(GAME_BOOT_CHECKS): tests/roster_capture.h $(SEMANTIC_HEADERS)
$(BUILD)/game/check-game-boot-sanitize: $(GAME_BOOT_PRESENT)
ifneq ($(strip $(DISC_IMAGE_OBJS)),)
.PHONY: check-disc-image
check-disc-image: $(BUILD)/ship3out $(BUILD)/game/check-game-boot
	tools/check_disc_image.sh "$(IMAGE)" "$(BUILD)"
.PHONY: check-disc-zip
check-disc-zip: $(BUILD)/ship3out
	python3 tests/disc_zip.py $<
endif
check-game-boot: $(GAME_BOOT_CHECKS)
	set -e; for stage in $(GAME_BOOT_STAGES) framepresent cards music movies updates detached-actions; do \
	    capture=$(BUILD)/game/game-$$stage-native.bin; \
	    case " $(GAME_BOOT_STAGES) " in *" $$stage "*) compare="tools/check_capture.sh $$capture game-$$stage.bin";; *) compare=:;; esac; \
	    $(call RUN_ASSET_CHECK,$(BUILD)/game/check-game-boot $$stage $$capture,$$compare); \
	    [ ! -e $(SKIPPED_CHECKS)/$@ ] || exit 0; \
	done; \
	$(call RUN_ASSET_CHECK,$(BUILD)/game/check-game-boot-sanitize framepresent $(BUILD)/game/game-framepresent-sanitize.bin,cmp $(BUILD)/game/game-framepresent-native.bin $(BUILD)/game/game-framepresent-sanitize.bin)
check-game-boot-split: $(BUILD)/game/check-game-boot
	set -e; for stage in $(GAME_BOOT_SPLIT_STAGES); do \
	    $(call RUN_ASSET_CHECK,$< $$stage $(BUILD)/game/game-$$stage-native.bin); \
	    [ ! -e $(SKIPPED_CHECKS)/$@ ] || break; \
	done
game-checks: check-game-boot check-game-boot-split
.PHONY: check-game-boot check-game-boot-split

$(BUILD)/game/check-semantic-native: tests/semantic_native.c src/game/semantic_native.c src/semantic_registry.c $(BUILD)/demo.o src/game/semantic_native.h $(GAME_MAIN_LIBS) $(GAME_MAIN_HEADERS) $(GAME_MAIN_HOST) $(wildcard include/wipe/semantic*.h) src/game/game_main.mk Makefile
	$(CC) $(GAME_GRAPHICS_CFLAGS) -Ithird_party $(CFLAGS) $(LDFLAGS) -o $@ tests/semantic_native.c src/game/semantic_native.c src/semantic_registry.c $(call GROUP_LIBS,$(GAME_MAIN_LIBS)) $(GAME_MAIN_HOST) $(BUILD)/demo.o $(SDL_LIBS) $(MUSIC_DECODER_LIBS) -lm
check-semantic-native: $(BUILD)/game/check-semantic-native
	$<
check-semantic: check-semantic-native
.PHONY: check-semantic-native
