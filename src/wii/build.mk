# Nintendo Wii homebrew: a DOL built with devkitPPC and libogc. Self-contained,
# so the desktop CC, CFLAGS and CPPFLAGS are never reused.
DEVKITPRO ?= /opt/devkitpro
WII_BUILD ?= build/wii
WII_TOOLS := $(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-
WII_ARCH := -mrvl -mcpu=750 -meabi -mhard-float
WII_CC := $(WII_TOOLS)gcc
WII_CFLAGS := -std=c11 -Wall -Wextra -O2 $(WII_ARCH) -DGEKKO -DHW_RVL \
    -I$(DEVKITPRO)/libogc/include -MMD -MP
WII_LDFLAGS := $(WII_ARCH) -L$(DEVKITPRO)/libogc/lib/wii
WII_LIBS := -lwiiuse -lbte -lfat -logc -lm
WII_ELF2DOL := $(DEVKITPRO)/tools/bin/elf2dol
WII_DIST := dist/apps/wiipout3

.PHONY: wii wii-dist
wii: $(WII_BUILD)/boot.dol

$(WII_BUILD)/main.o: src/wii/main.c src/wii/build.mk
	mkdir -p $(@D)
	$(WII_CC) $(WII_CFLAGS) -c -o $@ $<

$(WII_BUILD)/wiipout3.elf: $(WII_BUILD)/main.o src/wii/build.mk
	$(WII_CC) $(WII_LDFLAGS) -o $@ $< $(WII_LIBS)

$(WII_BUILD)/boot.dol: $(WII_BUILD)/wiipout3.elf
	$(WII_ELF2DOL) $< $@

-include $(WII_BUILD)/main.d

wii-dist: $(WII_BUILD)/boot.dol packaging/wii/meta.xml packaging/wii/icon.png LICENSE
	mkdir -p $(WII_DIST)
	cp $(WII_BUILD)/boot.dol packaging/wii/meta.xml packaging/wii/icon.png LICENSE $(WII_DIST)/
