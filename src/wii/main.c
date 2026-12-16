#include <stdio.h>
#include <stdlib.h>
#include <gccore.h>
#include <ogc/pad.h>
#include <wiiuse/wpad.h>

// Set from interrupt context, so the callbacks only raise a flag.
static volatile int reset_requested;
static volatile int power_requested;

static void on_reset(u32 irq, void *ctx) {
    (void)irq;
    (void)ctx;
    reset_requested = 1;
}

static void on_power(void) {
    power_requested = 1;
}

int main(void) {
    VIDEO_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    // The XFB must be uncached-addressable, hence K0 to K1.
    void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    // Interlaced modes need a second field before the picture is stable.
    if (mode->viTVMode & VI_INTERLACE) {
        VIDEO_WaitVSync();
    }

    WPAD_Init();
    PAD_Init();
    SYS_SetResetCallback(on_reset);
    SYS_SetPowerCallback(on_power);

    printf("Wiipout3 stub boot\n");
    SYS_Report("WIIPOUT3: stub boot ok\n");

    for (;;) {
        WPAD_ScanPads();
        PAD_ScanPads();
        if (WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME) {
            break;
        }
        if (PAD_ButtonsDown(0) & PAD_BUTTON_START) {
            break;
        }
        if (reset_requested) {
            break;
        }
        if (power_requested) {
            SYS_ResetSystem(SYS_POWEROFF, 0, 0);
        }
        VIDEO_WaitVSync();
    }

    exit(0);
}
