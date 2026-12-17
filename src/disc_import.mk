# The game source dialog plays or extracts CUE/BIN and CHD images. libchdr at the
# web build's pin is one unity object per target. Its private dr_flac is
# part of CHD decompression; enabling music codecs adds a separate libFLAC
# encoder for extracted CD tracks.
CHDR_SRC := build/deps/libchdr
CHDR_REV := 93d8c239ff0d4e8d7722985992649fce12d2463b
CHDR_CPPFLAGS := -I$(CHDR_SRC)/include

$(CHDR_SRC)/unity.c:
	rm -rf $(CHDR_SRC)
	git init -q $(CHDR_SRC)
	git -C $(CHDR_SRC) fetch -q --depth=1 https://github.com/rtissera/libchdr.git $(CHDR_REV)
	git -C $(CHDR_SRC) checkout -q --detach FETCH_HEAD
	touch $@

ifeq ($(findstring emcc,$(CC)),)
DISC_IMAGE_OBJS := $(BUILD)/disc_import.o $(BUILD)/disc_zip.o $(BUILD)/deps/chdr.o
ifeq ($(MUSIC_CODECS),1)
FLAC_CFLAGS ?= $(shell pkg-config --cflags flac)
FLAC_LIBS ?= $(shell pkg-config --libs flac)
DISC_FLAC_CFLAGS = $(FLAC_CFLAGS)
DISC_FLAC_LIBS = $(FLAC_LIBS)
DISC_IMAGE_OBJS += $(BUILD)/flac_encode.o
$(BUILD)/flac_encode.o: $(MUSIC_CONFIG)
$(BUILD)/flac_encode.o: WARN += $(SDL_CFLAGS) $(DISC_FLAC_CFLAGS)
endif
WINDOW_OBJS += $(DISC_IMAGE_OBJS) $(BUILD)/disc_setup.o $(BUILD)/disc_source.o $(BUILD)/music_setup.o
$(BUILD)/deps/chdr.o: $(CHDR_SRC)/unity.c src/disc_import.mk
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -w $(CHDR_CPPFLAGS) -I$(CHDR_SRC)/deps/lzma-25.01/include -I$(CHDR_SRC)/deps/miniz-3.1.1 \
	    -I$(CHDR_SRC)/deps/zstd-1.5.7 -DWANT_RAW_DATA_SECTOR=1 -DWANT_SUBCODE=1 -DVERIFY_BLOCK_CRC=1 \
	    -DMINIZ_ARCHIVE_APIS -DDRFLAC_API=static -c -o $@ $<
$(BUILD)/disc_import.o: $(CHDR_SRC)/unity.c $(MUSIC_CONFIG)
$(BUILD)/disc_import.o: CPPFLAGS += $(CHDR_CPPFLAGS) $(MUSIC_CPPFLAGS)
$(BUILD)/disc_import.o $(BUILD)/disc_zip.o: CPPFLAGS += -I$(CHDR_SRC)/deps/miniz-3.1.1
$(BUILD)/disc_zip.o: $(CHDR_SRC)/unity.c
$(BUILD)/disc_import.o $(BUILD)/disc_setup.o $(BUILD)/disc_source.o $(BUILD)/music_setup.o: WARN += $(SDL_CFLAGS)
$(BUILD)/music_setup.o: src/music_setup.h src/disc_setup.h src/game/music_source.h

# Headless CLI: wiipout3-data IMAGE OUTDIR extracts a disc without a window.
DATATOOL_OBJS := $(BUILD)/datatool/main.o $(DISC_IMAGE_OBJS)
$(BUILD)/wiipout3-data: $(DATATOOL_OBJS) | $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(DATATOOL_OBJS) $(SDL_LIBS) $(DISC_FLAC_LIBS) -lm
$(BUILD)/datatool/main.o: tools/datatool/main.c src/disc_import.h | $(BUILD)/datatool
	$(CC) $(WARN) $(CPPFLAGS) -Isrc $(CFLAGS) $(SDL_CFLAGS) -c -o $@ $<
$(BUILD)/datatool:
	mkdir -p $@
endif
