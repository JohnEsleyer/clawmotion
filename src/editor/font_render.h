#ifndef CLAWMOTION_FONT_RENDER_H
#define CLAWMOTION_FONT_RENDER_H

#ifdef HAVE_SDL2

#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>
#include "core/common.h"

enum {
    CM_FONT_UI   = 0,
    CM_FONT_MONO = 1,
    CM_FONT_COUNT = 2
};

typedef struct CMFontAtlas CMFontAtlas;

typedef struct CMFontSystem {
    SDL_Renderer *ren;
    float         dpi_scale;
    uint8_t      *ttf_data[CM_FONT_COUNT];
    size_t        ttf_len[CM_FONT_COUNT];
    CMFontAtlas  *atlases;
    size_t        atlas_count;
    size_t        atlas_cap;
} CMFontSystem;

bool  cm_font_sys_init(CMFontSystem *fs, SDL_Renderer *ren, float dpi_scale);
void  cm_font_sys_free(CMFontSystem *fs);
void  cm_font_sys_set_dpi(CMFontSystem *fs, float dpi_scale);

float cm_font_measure(CMFontSystem *fs, int font_id, float logical_px,
                      const char *text, size_t len);
float cm_font_line_height(CMFontSystem *fs, int font_id, float logical_px);
float cm_font_mono_advance(CMFontSystem *fs, float logical_px);

/* Draws smooth anti-aliased text in logical coordinates (scaled internally to HiDPI). */
void  cm_font_draw(CMFontSystem *fs, int font_id, float logical_px,
                   float x, float y, const char *text, size_t len, CMColor color);

#endif
#endif
