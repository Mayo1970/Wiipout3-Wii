/* Retail 800ee818, 800ee8c8, 800f4c40, 80141d6c, 80124954.
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "startup_loading.h"
#include "asset.h"
#include <libetc.h>
#include "ship_abort.h"

void ship_movie_clear(const RECT rectangles[2])
{
    VSync(0);
    SetDispMask(0);
    RECT first=rectangles[0];
    ClearImage(&first,0,0,0);
    DrawSync(0);
    RECT second=rectangles[1];
    ClearImage(&second,0,0,0);
    DrawSync(0);
}

void ship_startup_clear(const RECT rectangles[2])
{
    VSync(0);
    SetDispMask(0);
    RECT top=rectangles[0],bottom=rectangles[1];
    ClearImage(&top,0,0,0);
    DrawSync(0);
    ClearImage(&bottom,0,0,0);
    DrawSync(0);
    VSync(0);
    ClearImage(&top,0,0,0);
    DrawSync(0);
    ClearImage(&bottom,0,0,0);
    DrawSync(0);
}

void ship_startup_palettes(ShipFrame *frame)
{
    u8 colors[32]; /* PS1 memory: little-endian halfwords */
    RECT rectangle={800,480,16,1};
    ship_asset_put16(colors,0);
    for(unsigned bit=1;bit<=8;bit<<=1){
        for(unsigned i=1;i<16;++i)ship_asset_put16(colors+i*2,(i&bit)?0x8c63:0);
        ship_frame_upload(frame,&rectangle,colors);
        ++rectangle.y;
    }
}

QuadTextureResource *ship_shadow_texture(heap_blk *heap,ShipFrame *frame,
                                        const void *pixels,s16 blend)
{
    QuadTextureResource *texture=ship_heap_alloc_rear(heap,sizeof *texture);
    if(!texture)abort();
    texture->pixel_x=800;
    texture->pixel_y=256;
    texture->pixel_height=112;
    texture->pixel_width=32;
    ship_asset_put16(texture->u_top_right,255);
    ship_asset_put16(texture->u_bottom_right,255);
    ship_asset_put16(texture->v_bottom_left,111);
    ship_asset_put16(texture->v_bottom_right,111);
    texture->header.component_2_or_clut=(u16)((texture->palette_y<<6)|((s16)texture->palette_x>>4));
    texture->header.component_0_or_depth=0;
    ship_asset_put16(texture->u_top_left,128);
    ship_asset_put16(texture->v_top_left,0);
    ship_asset_put16(texture->v_top_right,0);
    ship_asset_put16(texture->u_bottom_left,128);
    texture->header.component_1_or_tpage=(u16)(((u32)(s32)blend<<5)|0x1c);
    RECT rectangle={800,texture->pixel_y,(s16)texture->pixel_width,
                    (s16)(texture->pixel_height*2)};
    ship_frame_upload(frame,&rectangle,(void *)pixels);
    return texture;
}

void ship_race_unload(ShipRaceUnload *state)
{
    if(state->link_status==2 && state->secondary>=0 &&
       state->ships[state->primary].cls==state->ships[state->secondary].cls)
        state->setup->ship_class_pool[1]=state->setup->ship_class_pool[0];
    *state->active=state->main;
    ship_heap_reset(state->temp,NULL);
    ship_sound_engine_start(state->sound,state->spatial,state->geometry,state->engine);
    for(unsigned i=0;i<16;++i){
        state->racers[i].previous_pad_buttons=0;
        state->racers[i].held_pad_buttons=0;
        state->racers[i].pressed_pad_buttons=0;
    }
    *state->texture_count=*state->texture_end;
}
