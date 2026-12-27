#ifndef CLAWMOTION_CLAY_RENDERER_SDL_H
#define CLAWMOTION_CLAY_RENDERER_SDL_H

#ifdef HAVE_SDL2

#include <SDL.h>
#include "clay.h"
#include "core/common.h"
#include "editor/font_render.h"

typedef enum {
    CM_ICON_FOLDER = 0,
    CM_ICON_FOLDER_OPEN,
    CM_ICON_FILE_CM,
    CM_ICON_FILE_CODE,
    CM_ICON_FILE_IMAGE,
    CM_ICON_FILE_MEDIA,
    CM_ICON_FILE_GENERIC,
    CM_ICON_CHEVRON_RIGHT,
    CM_ICON_CHEVRON_DOWN,
    CM_ICON_NEW_FILE,
    CM_ICON_NEW_FOLDER,
    CM_ICON_RENAME,
    CM_ICON_TRASH,
    CM_ICON_REFRESH,
    CM_ICON_EYE,
    CM_ICON_CODE,
    CM_ICON_TIMELINE,
    CM_ICON_LAYERS,
    CM_ICON_PLAY,
    CM_ICON_PAUSE,
    CM_ICON_STEP_BACK,
    CM_ICON_STEP_FWD,
    CM_ICON_CLOSE,
    CM_ICON_PLUS,
    CM_ICON_MINUS,
    CM_ICON_PANEL_LEFT,
    CM_ICON_PANEL_RIGHT,
    CM_ICON_DIAMOND,
    CM_ICON_ERROR,
    CM_ICON_CHECK,
    CM_ICON_COUNT
} CMIconId;

typedef struct {
    SDL_Renderer *ren;
    CMFontSystem *fonts;
    float         dpi_scale;

    /* Smooth SDF-baked textures */
    SDL_Texture  *circle_quad; /* 64x64 anti-aliased quarter circle */
    SDL_Texture  *circle_full; /* 64x64 anti-aliased full circle */
    SDL_Texture  *ring_tex;    /* 64x64 anti-aliased border ring cache */
    float         ring_last_ratio;
    SDL_Texture  *icons[CM_ICON_COUNT];

    /* Clip stack (logical coords) */
    SDL_Rect      clip_stack[32];
    int           clip_depth;
} CMClaySDLRenderer;

/* Custom render element types passed via Clay's .custom.customData */
typedef enum {
    CM_CUSTOM_ICON = 1,
    CM_CUSTOM_CODE_VIEW,
    CM_CUSTOM_TIMELINE_VIEW,
    CM_CUSTOM_VIEWPORT,
    CM_CUSTOM_SCRUB_BAR,
    CM_CUSTOM_INLINE_INPUT
} CMCustomKind;

typedef struct {
    CMCustomKind kind;
    CMIconId     icon;
    CMColor      color;
    void        *user;
} CMCustomPayload;

typedef void (*CMCustomDrawFn)(CMClaySDLRenderer *r, SDL_FRect logical_box,
                               const CMCustomPayload *payload, void *ctx);

bool cm_clay_sdl_init(CMClaySDLRenderer *r, SDL_Renderer *ren, CMFontSystem *fonts, float dpi);
void cm_clay_sdl_free(CMClaySDLRenderer *r);
void cm_clay_sdl_set_dpi(CMClaySDLRenderer *r, float dpi);

/* Clay measure text callback */
Clay_Dimensions cm_clay_measure_text(Clay_StringSlice text, Clay_TextElementConfig *cfg,
                                     void *userData);

/* Smooth drawing primitives (in logical coords) */
void cm_draw_rounded_rect(CMClaySDLRenderer *r, float x, float y, float w, float h,
                          float radius, CMColor color);
void cm_draw_rounded_rect_grad(CMClaySDLRenderer *r, float x, float y, float w, float h,
                               float radius, CMColor c0, CMColor c1);
void cm_draw_rounded_border(CMClaySDLRenderer *r, float x, float y, float w, float h,
                            float radius, float border_w, CMColor color);
void cm_draw_circle(CMClaySDLRenderer *r, float cx, float cy, float rad, CMColor color);
void cm_draw_icon(CMClaySDLRenderer *r, CMIconId id, float x, float y, float size, CMColor color);
void cm_draw_line_aa(CMClaySDLRenderer *r, float x0, float y0, float x1, float y1,
                     float thickness, CMColor color);

/* Render an entire Clay frame */
void cm_clay_sdl_render(CMClaySDLRenderer *r, Clay_RenderCommandArray cmds,
                        CMCustomDrawFn custom_cb, void *custom_ctx);

#endif
#endif
