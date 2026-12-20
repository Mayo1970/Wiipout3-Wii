#include "classic_models.h"
#include "classic_camera.h"
#include "classic_instruments.h"
#include "../scene/scene_pose.h"
#include "../scene/scene_sprite.h"
#include "classic_ot.h"
#include "shadow_grid.h"
#include "effects.h"
#include "asset.h"
#include "classic_billboards.h"
#include "classic_wake.h"

/* The ribbon is already sampled at the live nozzle. Repack its rings for
 * Classic's native clipping, shading and ordering, without moving it again. */
static void ribbon_model(ShipModel *model, SceneInstance *pose, int16_t pairs[][6], uint8_t quads[][24],
                         const SceneView *base, const DecodedEffect *first, const DecodedEffect *end)
{
    const int32_t *origin = first->draw.xyz[1];
    *pose = (SceneInstance){.mesh=UINT32_MAX, .mode=SCENE_MODEL_ORIENTED,
                            .rotation={4096,0,0,0,4096,0,0,0,4096}};
    for (unsigned a=0; a<3; ++a) pose->translation[a]=(uint32_t)origin[a]-base->position[a];
    unsigned n=0;
    while (first+n < end && n < SCENE_MODEL_VERTICES-4 &&
           (first[n].draw.motion_key>>20)==(first->draw.motion_key>>20)) {
        const SceneEffect *face=&first[n].draw;
        uint8_t *q=quads[n];
        q[0]=7;
        q[1]=5;
        q[2]=q[3]=0;
        for (unsigned k=0; k<4; ++k) {
            const unsigned i=(n & ~3u)+scene_trail_faces[n%4][k];
            q[4+k]=i;
            memcpy(q+8+4*k, face->color[k], 3);
            q[11+4*k]=0;
            for (unsigned a=0; a<3; ++a)
                pairs[i/2][i%2 ? 3+(a+1)%3 : a]=(uint32_t)face->xyz[k][a]-origin[a];
        }
        ++n;
    }
    model->vertices=pairs;
    model->primitives=&quads[0][0];
    model->primitive_count=n & ~3u;
    model->vertex_count=model->primitive_count+4;
}

/* Move the caster with the hull. Keep Classic's PAL floor, even when
 * it differs from the smoothed surface used by Remastered. */
static void classic_shadows(const DecodedScene *scene, unsigned v, const SceneView *camera, ShipRenderer *r)
{
    const DecodedView *view=scene->views+v, *old=scene->previous_views+v;
    const ViewObject eye={.x=camera->position[0],.y=camera->position[1],.z=camera->position[2]};
    ShipEffects scratch;
    for (unsigned i=0;i<view->classic.grid_count;++i) {
        const SceneClassicShadow *grid=view->classic.grids+i;
        const SceneRacePose *live=scene_live_pose(&scene->motion,grid->ship);
        const SceneShadow *shadow=view->shadows+grid->ship;
        const SceneShadow *before=&old->shadows[grid->ship];
        const bool moving=live && (scene->motion.phase || live->pitch_fraction);
        const bool blend=!live && scene->previous && scene->motion.steps>1 && before->head.type;
        const double t=blend ? (double)scene->motion.phase/scene->motion.steps : 1;
        float axis[2][3];
        if (moving) scene_shadow_axes(axis,shadow,live);
        int32_t corners[4][3];
        for (unsigned a=0;a<3;++a) {
            double center=shadow->center[a], across=shadow->across[a], aft=shadow->aft[a];
            if (moving) {
                center+=(double)live->position[a]-live->origin[a];
                across=axis[0][a];
                aft=axis[1][a];
            } else if (blend) {
                center=before->center[a]+(center-before->center[a])*t;
                across=before->across[a]+(across-before->across[a])*t;
                aft=before->aft[a]+(aft-before->aft[a])*t;
            }
            for (unsigned k=0;k<4;++k)
                corners[k][a]=(int32_t)SDL_round(center+(k&1 ? across : -across)+(k&2 ? aft : -aft));
        }
        shadow_ground(corners,grid->plane,grid->normal,grid->magnitude);
        if (view->view.classic_full) {
            bool fits=true;
            for (unsigned k=0;k<4;++k) fits &= classic_effect_fits(corners[k],camera->position,0);
            if (!fits) continue;
        }
        int16_t screen[4][2];
        int32_t depth[3];
        if (!shadow_project(r->gte,corners,&eye,screen,depth)) continue;
        shadow_grid(&scratch,screen);
        POLY_FT4 *tiles=(void *)r->packets;
        r->packets+=16*sizeof *tiles;
        for (unsigned row=0;row<4;++row) {
            ShipOrderingTag *bucket=r->ot+(depth[row==3 ? 2 : row]>>6);
            DR_MODE *mode=(void *)r->packets;
            r->packets+=sizeof *mode;
            setlen(mode,2);
            mode->code[0]=grid->mode;
            mode->code[1]=0;
            addPrim(bucket,mode);
            shadow_row(&scratch,tiles,row);
            for (unsigned col=0;col<4;++col) {
                POLY_FT4 *p=tiles+row*4+col;
                setPolyFT4(p);
                setSemiTrans(p,1);
                setRGB0(p,grid->intensity,grid->intensity,grid->intensity);
                p->tpage=grid->tpage;
                p->clut=grid->clut;
                p->u0=p->u2=grid->u[col];
                p->u1=p->u3=grid->u[col+1];
                p->v0=p->v1=grid->v[row];
                p->v2=p->v3=grid->v[row+1];
                addPrim(bucket,p);
            }
        }
    }
}

/* Between PAL pictures the nozzle moves relative to the recorded box. Read
 * around its last projected center, on the page that actually received it. */
static double glow_level(const uint16_t *vram, const int16_t center[2], const SceneClassicGlow *box)
{
    const int x=center[0]-box->width/2, y=center[1]-box->height/2;
    const int area=box->width*box->height;
    if (!area || x<0 || y<0 || x+box->width>SCENE_VRAM_W || y+box->height>SCENE_VRAM_H) return 0;
    unsigned lit=0;
    classic_raster_sync(x,y,box->width,box->height);
    for (int row=0; row<box->height; ++row) {
        const uint16_t *src=vram+(y+row)*SCENE_VRAM_W+x;
        for (int col=0; col<box->width; ++col) lit+=(src[col]&box->mask)==box->mask;
    }
    return 255.0*lit/area;
}

void classic_glow_sample(ClassicGlow *state, const DecodedScene *scene, double blend, bool pal)
{
    if (state->pal!=pal || state->generation!=scene->generation || state->epoch!=scene->resource_epoch) {
        memset(state,0,sizeof *state);
        state->generation=scene->generation;
        state->epoch=scene->resource_epoch;
        state->pal=pal;
    }
    /* Blend is measured in PAL ticks, including unpaced simulation phases.
     * Repeated presents and pauses must not advance the filter. */
    const double elapsed=(uint32_t)(scene->held-state->held)+(pal ? 0 : blend-state->blend);
    if (elapsed<=0) return;
    state->held=scene->held;
    state->blend=blend;
    double weight=0;
    for (unsigned v=0; v<scene->view_count; ++v) {
        const ClassicViewData *view=&scene->views[v].classic;
        ClassicGlowView *out=&state->view[v];
        const uint32_t visible=out->visible;
        out->visible=0;
        for (unsigned i=0; i<view->glow_count; ++i) {
            const SceneClassicGlow *box=&view->glows[i];
            const unsigned ship=box->ship;
            if (!pal) {
                if (!weight) weight=1-SDL_pow(0.5,elapsed);
                const double level=(visible & (1u<<ship)) ? glow_level(scene->vram,out->center[ship],box) : 0;
                out->brightness[ship]+=(level-out->brightness[ship])*weight;
                out->volume[ship]=(uint8_t)SDL_min(255.0,out->brightness[ship]*8);
                continue;
            }
            /* PAL consumes the previous shared transfer in submission order. */
            const int total=box->width*box->height;
            out->volume[ship]=total ? ship_effect_glow_volume(
                &state->brightness[box->ship],state->pixels,total,box->mask) : 0;
            if (!total) continue;
            uint8_t *dst=(uint8_t *)state->pixels;
            classic_raster_sync(box->x,box->y,box->width,box->height);
            for (int row=0; row<box->height; ++row) {
                const uint16_t *src=scene->vram+((box->y+row)&(SCENE_VRAM_H-1))*SCENE_VRAM_W;
                unsigned x=box->x & (SCENE_VRAM_W-1);
                for (unsigned left=box->width; left;) {
                    const unsigned n=SDL_min(left,SCENE_VRAM_W-x);
                    /* Stored as PS1 memory, as G's StoreImage does: glow_volume reads it so. */
                    for (unsigned k=0; k<n; ++k) ship_asset_put16(dst+k*sizeof *src,src[x+k]);
                    dst+=n*sizeof *src;
                    left-=n;
                    x=0;
                }
            }
            /* GP0 clears the unused half of an odd final transfer word. */
            if (total&1) memset((uint8_t *)&state->pixels[total>>1]+2,0,2);
        }
    }
}

static void classic_screen_glow(ShipRenderer *r, const ClassicViewData *view, unsigned ship,
                                const int32_t point[3], uint8_t volume)
{
    for (unsigned i=0; i<view->glow_count; ++i) {
        const SceneClassicGlow *box=&view->glows[i];
        if (box->ship!=ship) continue;
        /* The anchor is already camera-relative. The native packet builders
         * use only Classic's GTE, ordering table and packet arena. */
        ViewObject origin={0};
        ViewCamera eye={.object=&origin};
        ShipEffects effects;
        effects.renderer=r;
        effects.camera=&eye;
        const VECTOR pos={point[0],point[1],point[2],0};
        const CVECTOR color={box->color[0],box->color[1],box->color[2],0};
        ship_effect_flare(&effects,&pos,volume>>1,color,volume,SHIP_FLARE_CLASSIC);
        ship_effect_halo(&effects,ship,&pos,color,volume,box->page,SHIP_FLARE_CLASSIC);
        return;
    }
}

/* Disc vertices turn with the hull. Screen fans rotate only their anchor. */
static void classic_glow(const DecodedScene *scene, unsigned v, unsigned ship, unsigned layer,
                         size_t first, const SceneView *camera, double blend, ClassicGlowView *glow, ShipRenderer *r)
{
    const DecodedView *view=scene->views+v;
    const uint32_t key=scene->effects[first].draw.motion_key;
    const bool disc=layer==SCENE_EXHAUST_CORE, star=layer==SCENE_EXHAUST_FLARE;
    const unsigned count=disc ? 24 : star ? 4 : 8;
    const SceneRacePose *live=scene_live_pose(&scene->motion,ship);
    Gte g=*r->gte;
    int32_t x=0, y=0, z=0;
    for (unsigned triangle=0; triangle<count && first+triangle<view->effects_end; ++triangle) {
        const size_t i=first+triangle;
        const SceneEffect *fan=&scene->effects[i].draw;
        if (fan->motion_key!=key+triangle || fan->kind!=(disc ? SCENE_EFFECT_POLY : SCENE_EFFECT_FAN)) return;
        const DecodedEffect *old=!live && scene->previous && blend<1 && (disc || !triangle) ?
            scene_previous_effect(scene,v,fan->motion_key) : NULL;
        uint32_t xy[3];
        for (unsigned j=0; j<(disc ? 3 : !triangle); ++j) {
            const int32_t *anchor=disc ? fan->xyz[j] : fan->sprite.anchor;
            int32_t point[3];
            for (unsigned a=0; a<3; ++a) {
                double pos=(double)anchor[a]-view->view.position[a];
                if (live && (scene->motion.phase || live->pitch_fraction)) {
                    pos=live->position[a];
                    for (unsigned k=0; k<3; ++k)
                        pos+=live->rotation[3*a+k]/4096.0*
                            ((double)anchor[k]-view->view.position[k]-live->origin[k]);
                } else if (old) {
                    const int32_t *prior=disc ? old->draw.xyz[j] : old->draw.sprite.anchor;
                    const double before=(double)prior[a]-scene->previous_views[v].view.position[a];
                    pos=before+(pos-before)*blend;
                }
                point[a]=(int32_t)SDL_round(pos+camera->position[a]);
                if (view->view.classic_full && point[a]!=(int16_t)point[a]) return;
            }
            if (disc && !triangle && !j && glow->volume[ship])
                classic_screen_glow(r,&view->classic,ship,point,glow->volume[ship]);
            if (disc) ship_gte_vector(&g,j,point[0],point[1],point[2]);
            else for (unsigned a=0; a<3; ++a) gte_write_data(&g,9+a,point[a]);
        }
        if (disc) {
            gte_execute(&g,0x4a280030);
            if (gte_read_ctrl(&g,31)&0x80460000u) continue;
            for (unsigned k=0; k<3; ++k) xy[k]=gte_read_data(&g,12+k);
            if (!triangle) {
                glow->center[ship][0]=(int16_t)xy[0]+view->view.offset[0];
                glow->center[ship][1]=(int16_t)(xy[0]>>16)+view->view.offset[1];
                glow->visible|=1u<<ship;
            }
            z=gte_read_data(&g,19);
        } else {
          if (!triangle) {
            gte_execute(&g,SHIP_GTE_RTIRTR);
            x=gte_read_data(&g,9);
            y=gte_read_data(&g,10);
            z=gte_read_data(&g,11);
            if (z<=0) return;
          }
          ship_gte_vector(&g,0,0,0,0);
          for (unsigned k=0; k<3; ++k) {
            gte_write_ctrl(&g,5,(int16_t)((uint32_t)x+fan->sprite.offset[k][0]));
            gte_write_ctrl(&g,6,(int16_t)((uint32_t)y+fan->sprite.offset[k][1]));
            gte_write_ctrl(&g,7,z);
            gte_execute(&g,SHIP_GTE_RTPS);
            if (!k && (gte_read_ctrl(&g,31)&0x80460000u)) return;
            xy[k]=gte_read_data(&g,14);
          }
        }
        POLY_G3 *p=(void *)r->packets;
        r->packets+=sizeof *p;
        setPolyG3(p);
        setSemiTrans(p,1);
        setRGB0(p,fan->color[0][0],fan->color[0][1],fan->color[0][2]);
        setRGB1(p,fan->color[1][0],fan->color[1][1],fan->color[1][2]);
        setRGB2(p,fan->color[2][0],fan->color[2][1],fan->color[2][2]);
        setXY3(p,xy[0],xy[0]>>16,xy[1],xy[1]>>16,xy[2],xy[2]>>16);
        ship_renderer_link(r->ot+5+((disc || star) ? SDL_max(z-64,0)>>6 : 0),p);
    }
}

/* Keep the GTE reciprocal, rounding and depth cue where representable.
 * Outside its input or accumulator range, rotate before narrowing and
 * project in whole pixels. The GP0 coordinates are signed 11-bit. */
static int32_t classic_effect_point(ShipRenderer *r, const SceneView *base, const int32_t anchor[3],
                                    uint32_t *xy, const SceneSpriteScale *smoke, int *cue)
{
    Gte *g=r->gte;
    int64_t point[3];
    bool fits=true;
    for (unsigned a=0; a<3; ++a) {
        point[a]=(int64_t)anchor[a]-base->position[a]+r->translation[a];
        fits &= point[a]>=INT16_MIN && point[a]<=INT16_MAX;
    }
    int64_t p[3];
    if (fits) {
        const int16_t dqa=g->dqa;
        const int32_t dqb=g->dqb;
        if (smoke) {
            g->dqa=smoke->dqa;
            g->dqb=smoke->dqb;
        }
        ship_gte_vector(g,0,point[0],point[1],point[2]);
        gte_execute(g,SHIP_GTE_RTPS);
        if (smoke) {
            g->dqa=dqa;
            g->dqb=dqb;
        }
        if (g->mac[3]<=0) return 0;
        if (g->mac[3]<=UINT16_MAX && g->mac[1]==g->ir[1] && g->mac[2]==g->ir[2]) {
            if (smoke) *cue=g->ir[0];
            *xy=gte_read_data(g,14);
            return g->mac[3];
        }
        for (unsigned a=0; a<3; ++a) p[a]=g->mac[a+1];
    } else {
        for (unsigned a=0; a<3; ++a) {
            int64_t dot=0;
            for (unsigned k=0; k<3; ++k) dot+=point[k]*g->rt[a][k];
            p[a]=(dot>>12)+g->tr[a];
        }
        if (p[2]<=0) return 0;
    }
    uint32_t result=0;
    for (unsigned a=0; a<2; ++a) {
        const int64_t n=p[a]*g->h;
        const int64_t pixel=((a ? g->ofy : g->ofx)>>16)+(n<0 ? n-p[2]+1 : n)/p[2];
        if (pixel < -1024 || pixel > 1023) return 0;
        result|=(uint32_t)(uint16_t)pixel<<(a*16);
    }
    *xy=result;
    return p[2]>INT32_MAX ? INT32_MAX : (int32_t)p[2];
}

/* Two consecutive sparks share one projection and OT bucket. A trail
 * uses the same four points for one continuous shaded polyline. */
static void classic_debris(ShipRenderer *r, const SceneView *base, const SceneEffect *first,
                           const SceneEffect *second)
{
    uint32_t xy[4];
    unsigned visible=3, depth;
    if (base->classic_full) {
        const int32_t (*last)[3]=second ? second->xyz : first->xyz+2;
        int32_t z[4];
        for (unsigned k=0;k<4;++k)
            z[k]=classic_effect_point(r,base,k<2 ? first->xyz[k] : last[k-2],xy+k,NULL,NULL);
        /* A missing partner must not hide the surviving impact line. */
        visible=(z[0] && z[1]) | ((z[2] && z[3])<<1);
        if (!visible || (!second && visible!=3)) return;
        depth=SDL_min(visible&2 ? z[3] : z[1],UINT16_MAX);
    } else {
        uint32_t offset[3];
        for (unsigned a=0; a<3; ++a)
            offset[a]=(uint32_t)r->translation[a]-base->position[a];
        ship_gte_four(r->gte,first->xyz,second ? second->xyz : first->xyz+2,offset,xy);
        if (gte_read_ctrl(r->gte,31) & 0x80460000u) return;
        depth=gte_read_data(r->gte,19);
    }
    ShipOrderingTag *bucket=r->ot+5+(depth>>6);
    if (second) {
        for (unsigned i=0;i<2;++i) {
            if (!(visible & (1u<<i))) continue;
            const uint8_t (*rgb)[3]=(i ? second : first)->color;
            LINE_G2 *p=(void *)r->packets;
            r->packets+=sizeof *p;
            setLineG2(p);
            setSemiTrans(p,1);
            setRGB0(p,rgb[0][0],rgb[0][1],rgb[0][2]);
            setRGB1(p,rgb[1][0],rgb[1][1],rgb[1][2]);
            p->p1=0;
            setXY2(p,xy[2*i],xy[2*i]>>16,xy[2*i+1],xy[2*i+1]>>16);
            ship_renderer_link(bucket,p);
        }
    } else {
        const uint8_t (*rgb)[3]=first->color;
        LINE_G4 *p=(void *)r->packets;
        r->packets+=sizeof *p;
        setLineG4(p);
        setSemiTrans(p,1);
        setRGB0(p,rgb[0][0],rgb[0][1],rgb[0][2]);
        setRGB1(p,rgb[1][0],rgb[1][1],rgb[1][2]);
        setRGB2(p,rgb[2][0],rgb[2][1],rgb[2][2]);
        setRGB3(p,rgb[3][0],rgb[3][1],rgb[3][2]);
        p->p1=0;
        setXY4(p,xy[0],xy[0]>>16,xy[1],xy[1]>>16,xy[2],xy[2]>>16,xy[3],xy[3]>>16);
        ship_renderer_link(bucket,p);
    }
}

/* Anchors are relative to the PAL eye. Full evaluates size at the actual
 * depth, not at the possibly wrapped native packet's SZ. */
static void classic_particle(ShipRenderer *r, const SceneEffect *draw, const SceneView *base)
{
    const unsigned key=draw->motion_key & 0xf0000000u;
    const bool event=key==SCENE_EFFECT_KEY_EVENT || key==SCENE_EFFECT_KEY_SPARK;
    const int32_t *anchor=draw->sprite.anchor;
    uint32_t xy;
    int32_t depth;
    int cue=-1;
    const bool sized=draw->kind==SCENE_EFFECT_SIZED;
    if (base->classic_full) {
        depth=classic_effect_point(r,base,anchor,&xy,sized && event ? &draw->sprite.scale : NULL,&cue);
        if (!depth) return;
    } else {
        int32_t point[3];
        for (unsigned a=0; a<3; ++a) {
            point[a]=(uint32_t)anchor[a]-base->position[a]+r->translation[a];
            if (event && (point[a]<INT16_MIN || point[a]>INT16_MAX)) return;
        }
        ship_gte_vector(r->gte,0,point[0],point[1],point[2]);
        gte_execute(r->gte,SHIP_GTE_RTPS);
        depth=gte_read_data(r->gte,19);
        if (!depth) return;
        if (event && !(draw->space & SCENE_EFFECT_VOLUME) && (gte_read_ctrl(r->gte,31) & 0x80460000u)) return;
        xy=gte_read_data(r->gte,14);
    }
    ShipOrderingTag *bucket=r->ot+(SDL_min(depth,UINT16_MAX)>>(event ? 6 : 7));
    const int x=(int16_t)xy, y=(int16_t)(xy>>16);
    if (key==SCENE_EFFECT_KEY_SPARK) {
        LINE_F2 *p=(void *)r->packets;
        r->packets+=sizeof *p;
        setLineF2(p);
        setSemiTrans(p,1);
        setRGB0(p,255,255,255);
        setXY2(p,x,y,x,y);
        ship_renderer_link(bucket,p);
        return;
    }
    const int32_t (*o)[2]=draw->sprite.offset;
    int32_t offsets[4][2];
    if (sized) {
        scene_sprite_offsets(offsets,&draw->sprite.scale,depth,r->gte->h,cue);
        o=offsets;
    }
    if (base->classic_full)
        for (unsigned k=0; k<4; ++k)
            if ((uint32_t)o[k][0]+x+1024u>=2048 || (uint32_t)o[k][1]+y+1024u>=2048) return;
    if (event && !(draw->flags & SCENE_DRAW_TEXTURED)) {
        POLY_F4 *p=(void *)r->packets;
        r->packets+=sizeof *p;
        setPolyF4(p);
        setSemiTrans(p,1);
        setRGB0(p,draw->color[0][0],draw->color[0][1],draw->color[0][2]);
        setXY4(p,x+o[0][0],y+o[0][1],x+o[1][0],y+o[1][1],x+o[2][0],y+o[2][1],x+o[3][0],y+o[3][1]);
        if ((draw->tpage & 0x60)==0x40) {
            /* Subtractive events bracket the quad with draw modes. */
            DR_MODE *mode=(void *)r->packets;
            r->packets+=2*sizeof *mode;
            for (unsigned i=0;i<2;++i) {
                setlen(mode+i,2);
                mode[i].code[0]=0xe1000400u | (draw->tpage & 0x200) | ((i+1)<<5);
                mode[i].code[1]=0;
            }
            ship_renderer_link(bucket,mode);
            ship_renderer_link(bucket,p);
            ship_renderer_link(bucket,mode+1);
        } else ship_renderer_link(bucket,p);
        return;
    }
    POLY_FT4 *p=(void *)r->packets;
    r->packets+=sizeof *p;
    setPolyFT4(p);
    setSemiTrans(p,1);
    setRGB0(p,draw->color[0][0],draw->color[0][1],draw->color[0][2]);
    setXY4(p,x+o[0][0],y+o[0][1],x+o[1][0],y+o[1][1],x+o[2][0],y+o[2][1],x+o[3][0],y+o[3][1]);
    setUV4(p,draw->uv[0],draw->uv[0]>>8,draw->uv[1],draw->uv[1]>>8,
             draw->uv[2],draw->uv[2]>>8,draw->uv[3],draw->uv[3]>>8);
    p->tpage=draw->tpage;
    p->clut=draw->clut;
    ship_renderer_link(bucket,p);
}

/* Preserve the authored OT slot, packet code, UVs and material. Marker
 * attachments rotate with the ship; the orange arrow stays world-up. */
static void classic_anchor(const DecodedScene *scene, unsigned v, Gte *g, const SceneView *camera,
                           const ClassicPatch *patch, uint32_t *words)
{
    const DecodedView *view=scene->views+v;
    const size_t i=view->remastered.overlays_first+patch->index;
    if (i>=view->remastered.overlays_end) return;
    const SceneOverlay *draw=&scene->remastered.overlays[i].draw;
    const bool arrow=patch->kind==SCENE_PATCH_INDICATOR;
    const unsigned stride=arrow ? 1 : 2;
    if (draw->head.type!=SCENE_ANCHORED_OVERLAY || !draw->target_ship || draw->target_ship>SCENE_SHIP_COUNT ||
        patch->words!=1+stride*draw->corners) return;
    const SceneRacePose *pose=scene_live_pose(&scene->motion,draw->target_ship-1);
    int32_t xyz[3];
    for (unsigned a=0;a<3;++a) {
        double pos=(double)draw->anchor[a]-view->view.position[a];
        if (pose && (scene->motion.phase || pose->pitch_fraction)) {
            if (arrow) pos+=(double)pose->position[a]-pose->origin[a];
            else {
                pos=pose->position[a];
                for (unsigned k=0;k<3;++k)
                    pos+=pose->rotation[3*a+k]/4096.0*
                         ((double)draw->anchor[k]-view->view.position[k]-pose->origin[k]);
            }
        }
        xyz[a]=(int32_t)SDL_round(pos+camera->position[a]);
    }
    ship_gte_vector(g,0,xyz[0],xyz[1],xyz[2]);
    gte_execute(g,SHIP_GTE_RTPS);
    const uint32_t xy=gte_read_data(g,14), depth=gte_read_data(g,19);
    const bool visible=arrow ? depth>=701 : !(gte_read_ctrl(g,31)&0x80460000u);
    const int scale=arrow && visible ? 0x400000u/depth : 2048;
    for (unsigned k=0;k<draw->corners;++k) {
        const int x=(int16_t)xy+((draw->xy[k][0]*scale)>>11);
        const int y=(int16_t)(xy>>16)+((draw->xy[k][1]*scale)>>11);
        words[1+stride*k]=visible ? (uint16_t)x | ((uint32_t)y<<16) : 0;
    }
}

static void classic_patches(const DecodedScene *scene, unsigned v, Gte *g, const SceneView *camera)
{
    const ClassicViewData *view=&scene->views[v].classic;
    for (size_t i=view->patches_first;i<view->patches_end;++i) {
        const ClassicPatch *p=scene->classic.patches+i;
        uint8_t *packet=scene->classic.retained.packets+p->offset;
        /* Packets are PS1 memory; patch host words, then store them back. */
        uint32_t words[9], original[9];
        for (unsigned k=0;k<p->words;++k) words[k]=original[k]=psyz_prim_get32(&p->original[k]);
        if (p->kind==SCENE_PATCH_ANCHOR || p->kind==SCENE_PATCH_INDICATOR)
            classic_anchor(scene,v,g,camera,p,words);
        else
            classic_instruments_patch(scene,v,p->kind,p->index,words,original);
        for (unsigned k=0;k<p->words;++k) psyz_prim_put32(packet+k*4,words[k]);
    }
}

static void classic_flares(const DecodedScene *scene, unsigned v, const SceneView *camera, double blend,
                           ClassicGlowView *glow, ShipRenderer *r)
{
    const DecodedView *view=scene->views+v;
    const unsigned flares=view->view.classic_flares;
    unsigned submitted[SCENE_EXHAUST_CORE+1]={0};
    for (size_t i=view->effects_first; flares && i<view->effects_end; ++i) {
        const uint32_t key=scene->effects[i].draw.motion_key;
        if ((key & 0xf00fffffu)!=SCENE_EFFECT_KEY_EXHAUST) continue;
        const unsigned layer=(key>>20)&255u, ship=layer/SCENE_EXHAUST_LAYERS;
        const unsigned part=layer%SCENE_EXHAUST_LAYERS;
        if (ship>=SCENE_SHIP_COUNT || part>SCENE_EXHAUST_CORE ||
            !(flares & ~submitted[part] & (1u<<ship))) continue;
        classic_glow(scene,v,ship,part,i,camera,blend,glow,r);
        submitted[part] |= 1u<<ship;
    }
}

void classic_models_submit(const DecodedScene *scene, unsigned v, double blend, bool trackside,
                           ClassicGlowView *glow, ShipRenderer *r)
{
    const DecodedView *view = &scene->views[v];
    size_t run=trackside ? view->classic.runs_end : view->classic.runs_first;
    const bool stepped=scene->step_phase && scene->step_phase==scene->motion.phase;
    const bool shadows=!trackside && view->classic.grid_count;
    if (view->classic.instances_first == view->classic.instances_end && run==view->classic.runs_end && !shadows &&
        (trackside || (!view->view.classic_flares && !view->view.classic_live && !view->view.classic_full))) return;
    const SceneView *camera;
    SceneView scratch;
    double t=scene_camera_blend(scene,blend);
    const float *live_eye = classic_sample_camera(scene,v,&t,&scratch,&camera);
    if (t==1) blend=1;
    ResolvedView delta[2];
    /* A turning PAL eye needs the same rebasing as a live one. Otherwise
     * resolved hulls blend in two different camera spaces while the nozzle
     * and the circuit are projected through the sampled eye. */
    const bool rebase=!trackside && (live_eye || (scene->previous && blend<1 &&
        memcmp(view->view.rotation,scene->previous_views[v].view.rotation,sizeof camera->rotation)));
    if (rebase) {
        float rotation[9];
        if (!live_eye)
            for (unsigned k=0;k<9;++k) rotation[k]=camera->rotation[k];
        const float *eye=live_eye ? live_eye : rotation;
        resolved_camera_delta(delta,&view->view,camera,eye);
        if (scene->previous) resolved_camera_delta(delta+1,&scene->previous_views[v].view,camera,eye);
    }
    classic_set_camera(r,camera,live_eye);
    if (!trackside && view->classic.patches_first!=view->classic.patches_end)
        classic_patches(scene,v,r->gte,camera);
    if (shadows) classic_shadows(scene,v,camera,r);
    const ClassicPackets *retained=&scene->classic.retained;
    if (!trackside && view->view.classic_live) {
        /* A matching step replaces the whole native pool, even if empty. */
        const ClassicPackets *pool=stepped ? &scene->classic.step[v] : retained;
        const size_t limit=stepped ? pool->run_count : view->classic.runs_end;
        for (size_t i=stepped ? 0 : view->classic.runs_first;i<limit;++i)
            if (pool->runs[i].stage==SCENE_CLASSIC_POOL) classic_link_run(pool,pool->runs+i,r->ot);
    }
    const DecodedEffect *ribbons[SCENE_SHIP_COUNT]={0}, *end=NULL;
    bool flares=!trackside && view->view.classic_flares;
    if (flares && view->view.classic_live) {
        classic_flares(scene,v,camera,t,glow,r);
        flares=false;
    }
    const bool world_effects=view->view.classic_live || view->view.classic_full;
    if (!trackside && (scene->motion.steps>1 || world_effects)) {
        /* A full supplemental pool must never crowd out retail slots. */
        struct { unsigned particles, sparks, lines, trails; } pools[2]={{0}};
        /* PAL presentation can have substepped simulation, but it replaces
         * the packets from the PAL draw, not a different phase's pool. */
        const bool use_step=stepped && (view->view.classic_live || !view->view.classic_full);
        const DecodedEffect *effects=use_step ? scene->step_effects : scene->effects;
        const size_t last=use_step ? scene->step_end[v] : view->effects_end;
        unsigned fans=0, glints=0;
        for (size_t i=use_step ? scene->step_first[v] : view->effects_first; i<last; ++i) {
            const SceneEffect *face=&effects[i].draw;
            const uint32_t key=face->motion_key & 0xf0000000u;
            if (view->view.classic_live && face->kind==SCENE_EFFECT_ROAD_GLOW && fans<SCENE_SHIP_COUNT) {
                if (!view->view.classic_full || classic_effect_fits(face->road.center,r->translation,1280))
                    classic_road_fan(r,&face->road);
                ++fans;
                continue;
            }
            if (view->view.classic_live && face->kind==SCENE_EFFECT_ROAD_GLINT &&
                glints<SCENE_SHIP_COUNT*SCENE_ROAD_GLINTS) {
                if (!view->view.classic_full || classic_effect_fits(face->glint.center,r->translation,0))
                    classic_road_glint(r,face);
                ++glints;
                continue;
            }
            const unsigned pool=!!(face->motion_key & SCENE_EFFECT_PRIVATE);
            if (pool && !view->view.classic_full &&
                (key==SCENE_EFFECT_KEY_DEBRIS || key==SCENE_EFFECT_KEY_SPARK ||
                 key==SCENE_EFFECT_KEY_PARTICLE || key==SCENE_EFFECT_KEY_EVENT)) continue;
            if (world_effects && key==SCENE_EFFECT_KEY_DEBRIS && face->kind==SCENE_EFFECT_LINE) {
                if (face->corners==4 && pools[pool].trails<SCENE_DEBRIS_TRAILS) {
                    classic_debris(r,&view->view,face,NULL);
                    ++pools[pool].trails;
                } else if (face->corners==2 && pools[pool].lines+2<=SCENE_DEBRIS_COUNT && i+1<last) {
                    const SceneEffect *next=&effects[i+1].draw;
                    if (next->kind==SCENE_EFFECT_LINE && next->corners==2 &&
                        (next->motion_key & 0xf0000000u)==SCENE_EFFECT_KEY_DEBRIS &&
                        !((next->motion_key ^ face->motion_key) & SCENE_EFFECT_PRIVATE)) {
                        classic_debris(r,&view->view,face,next);
                        pools[pool].lines+=2;
                        ++i;
                    }
                }
                continue;
            }
            if (world_effects && face->kind==SCENE_EFFECT_PIXELS &&
                key==SCENE_EFFECT_KEY_SPARK && pools[pool].sparks<SCENE_EVENT_CAPACITY) {
                classic_particle(r,face,&view->view);
                ++pools[pool].sparks;
                continue;
            }
            if (world_effects && (face->kind==SCENE_EFFECT_PIXELS || face->kind==SCENE_EFFECT_SIZED) &&
                (key==SCENE_EFFECT_KEY_PARTICLE || key==SCENE_EFFECT_KEY_EVENT) &&
                pools[pool].particles<SCENE_PARTICLE_COUNT+SCENE_EVENT_CAPACITY) {
                classic_particle(r,face,&view->view);
                ++pools[pool].particles;
            }
            /* Full also visits this pool at a fixed PAL display flip. Its
             * queued ribbon already has the right pose; only live views
             * replace that mesh with the detached substep history. */
            if (!view->view.classic_live && scene->motion.steps<=1) continue;
            const unsigned layer=(face->motion_key>>20)&255u, id=layer/SCENE_EXHAUST_LAYERS;
            if (face->kind==SCENE_EFFECT_POLY && (use_step || (face->space & SCENE_EFFECT_STEPPED)) &&
                (face->motion_key & 0xf0000000u)==SCENE_EFFECT_KEY_EXHAUST &&
                layer%SCENE_EXHAUST_LAYERS==SCENE_EXHAUST_RIBBON && id<SCENE_SHIP_COUNT && !ribbons[id])
                ribbons[id]=effects+i;
        }
        if (last) end=effects+last;
    }
    if (!trackside && (view->view.classic_live || view->view.classic_full)) {
        classic_billboards_submit(scene,v,camera,r,live_eye);
        if (view->view.classic_live) classic_wings_submit(scene,v,camera,r);
    }
    bool world_matrix=true;
    int16_t morph[SCENE_MODEL_VERTICES/2][6];
    uint8_t quads[SCENE_MODEL_VERTICES-4][24];
    ShipModelVertex xy[SCENE_MODEL_VERTICES];
    for (size_t at=view->classic.instances_first;;) {
        while (run<view->classic.runs_end && retained->runs[run].model_at<=at) {
            const ClassicRun *layer=&retained->runs[run++];
            if (layer->stage==SCENE_CLASSIC_MIDDLE) classic_link_run(retained,layer,r->ot);
        }
        const SceneClassicInstance *inst = at==view->classic.instances_end ? NULL :
            (const void *)(scene->classic.instances+at);
        /* PAL retains the subtractive shadows in the middle runs. Insert
         * glow after them but before queued models: equal-depth buckets
         * draw last-in first, and saturated blends don't commute. */
        if (flares && (!inst || inst->pose.mode!=SCENE_MODEL_WORLD)) {
            classic_flares(scene,v,camera,t,glow,r);
            flares=false;
        }
        if (!inst) break;
        const SceneInstance *obj = &inst->pose;
        at += obj->head.bytes;
        if ((obj->mode == SCENE_MODEL_WORLD) != trackside) continue;
        const SceneClassicBasis *basis = (const void *)(inst+1);
        const uint8_t *p = (const void *)(basis+inst->has_world);
        ShipModel model = {.vertex_count=inst->inline_vertices,.primitive_count=inst->primitives};
        if (inst->inline_vertices) {
            model.vertices=(int16_t (*)[6])(void *)p;
            p+=(inst->inline_vertices+1)/2*sizeof *model.vertices;
        } else {
            const DecodedModel *mesh=&scene->models[obj->mesh];
            model.vertices=(int16_t (*)[6])(void *)(scene->points+mesh->first);
            model.vertex_count=mesh->count;
        }
        model.primitives=p;
        ShipModelSettings settings = {.depth_bias=inst->depth_bias,.color=inst->tint,.override_color=inst->tinted};
        if (obj->mode == SCENE_MODEL_WORLD) {
            if (!world_matrix) classic_set_camera(r,camera,live_eye);
            world_matrix=true;
            settings.track_space=true;
            settings.reject_depth_wrap=view->view.classic_full;
            for (unsigned a=0; a<3; ++a) settings.translation[a]=(uint32_t)camera->position[a]+(uint32_t)obj->translation[a];
            if (!inst->inline_vertices && classic_outside(r,&scene->models[obj->mesh].bounds,settings.translation,
                                                          view->view.classic_full))
                continue;
            ship_renderer_model(r,&model,xy,&settings);
            continue;
        }
        const unsigned slot = obj->owner-SCENE_OWNER_SHIP;
        const bool ship = slot < SCENE_SHIP_COUNT*4;
        const unsigned shell = obj->owner-SCENE_OWNER_SHIP_EFFECT;
        const unsigned trail = obj->owner-SCENE_OWNER_TRAIL;
        const SceneRacePose *live = ship ? scene_live_pose(&scene->motion,slot/4) :
            shell < SCENE_SHIP_COUNT*2 ? scene_live_pose(&scene->motion,shell/2) :
            trail < SCENE_SHIP_COUNT ? scene_live_pose(&scene->motion,trail) : NULL;
        SceneInstance oriented;
        if (trail<SCENE_SHIP_COUNT && ribbons[trail]) {
            ribbon_model(&model,&oriented,morph,quads,&view->view,ribbons[trail],end);
            obj=&oriented;
            live=NULL;
        } else if (inst->has_world && scene->motion.steps > 1 && (live || (obj->owner>>16)==(SCENE_OWNER_WEAPON>>16))) {
            oriented=*obj;
            oriented.mode=SCENE_MODEL_ORIENTED;
            memcpy(oriented.rotation,basis->rotation,sizeof oriented.rotation);
            memcpy(oriented.translation,basis->position,sizeof oriented.translation);
            obj=&oriented;
        }
        ShipModelMatrix matrix;
        MATRIX m;
        if (obj->mode == SCENE_MODEL_RESOLVED && !live_eye && (!scene->previous || blend >= 1)) {
            memcpy(m.m,obj->rotation,sizeof obj->rotation);
            memcpy(matrix.translation,obj->translation,sizeof matrix.translation);
        } else {
            ModelPose pose;
            pose_model(&pose,scene,camera,obj,live,rebase ? delta : NULL,blend,ship);
            if (pose.previous != UINT32_MAX) {
                /* Only the bird morphs between two resident meshes. Keep its
                 * scratch packed so Classic clipping sees the very same points. */
                const int16_t *prev = scene->points[pose.previous];
                const int16_t *now = scene->points[pose.first];
                for (unsigned i=0; i<(model.vertex_count+1)/2*6; ++i)
                    morph[i/6][i%6]=(int16_t)SDL_roundf(prev[i]+(now[i]-prev[i])*pose.blend);
                model.vertices=morph;
            }
            for (unsigned a=0; a<3; ++a) {
                for (unsigned k=0; k<4; ++k) {
                    double x=0;
                    if (pose.flags & POSE_RESOLVED) x=pose.row[a][k]*2;
                    else {
                        for (unsigned j=0;j<3;++j) x+=(live_eye ? live_eye[3*a+j] : camera->rotation[3*a+j])*pose.row[j][k];
                        x*= (a==1 ? camera->aspect/256.0 : 1)*(2.0/4096);
                        if (a==2 && k==3) x+=camera->distance;
                    }
                    if (k==3) matrix.translation[a]=(int32_t)SDL_round(x);
                    else m.m[a][k]=(int16_t)SDL_round(x*4096);
                }
            }
        }
        if (view->view.classic_full && matrix.translation[2]>UINT16_MAX) continue;
        for (unsigned i=0;i<5;++i) matrix.rotation[i]=ship_matrix_rotation_word(&m,i);
        model.matrix=&matrix;
        world_matrix=false;
        ship_renderer_model(r,&model,xy,&settings);
    }
}
