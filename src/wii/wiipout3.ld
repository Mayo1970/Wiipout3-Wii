/* rvl.ld plus MEM2 statics. The largest statics do not fit MEM1, so they sit
 * in MEM2, which the DOL never loads (COPY): main() zeroes them. */
SECTIONS
{
    .mem2 0x90002000 (COPY) : {
        __wii_mem2_start = .;
        *(.bss.game .bss.sent_meshes .bss.vram_hi .bss.mirror .bss.sn .bss.fifo)
        *(.bss.owners .bss.audio .bss.ram .bss.spu_writes .bss.packets.* .bss.ship_scene_point_revision .bss.music_ring .bss.worker_stack .bss.card_images .bss.card_copy .bss.trial_file .bss.writer_stack .bss.profile_rows)
        . = ALIGN(32);
        __wii_mem2_end = .;
    }
}
/* Arena 2 (MEM2 heap, IOS buffers) starts after them; main() also enforces it at run time. */
__Arena2Lo = __wii_mem2_end;
INCLUDE rvl.ld
