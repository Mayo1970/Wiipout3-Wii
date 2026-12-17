#ifndef SHIP_GAME_GPU_PACKETS_H
#define SHIP_GAME_GPU_PACKETS_H

#include <libgpu.h>
#include <stdint.h>

/* The retail OT footer includes four GP0 words per packet. Its second
 * template originally spans the following display-constant halfwords. */
#ifdef PSYZ_PRIM_SWAPPED
#pragma scalar_storage_order little-endian
#endif
typedef struct {
    OT_TYPE header;
    uint32_t words[4];
} ShipGpuOtagFooter;
#ifdef PSYZ_PRIM_SWAPPED
#pragma scalar_storage_order default
/* A byte-swapped pointer has no link-time form; the link is set at startup. */
#define SHIP_GPU_FOOTER_CONST
#else
#define SHIP_GPU_FOOTER_CONST const
#endif

extern SHIP_GPU_FOOTER_CONST ShipGpuOtagFooter ship_gpu_otag_packet;
extern SHIP_GPU_FOOTER_CONST ShipGpuOtagFooter ship_gpu_otag_link_packet;
extern const uint16_t gpu_horizontal_ranges[2][5][2];
extern const uint8_t gpu_dot_clock_multipliers[8];

#endif
