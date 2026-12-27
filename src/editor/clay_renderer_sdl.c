#ifdef HAVE_SDL2

#define CLAY_IMPLEMENTATION
#include "clay.h"

#include "editor/clay_renderer_sdl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float sd_box(float px, float py, float bx, float by) {
    float dx = fabsf(px) - bx;
    float dy = fabsf(py) - by;
    float ox = fmaxf(dx, 0.0f);
    float oy = fmaxf(dy, 0.0f);
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0.0f);
}

static float sd_round_box(float px, float py, float bx, float by, float r) {
    return sd_box(px, py, bx - r, by - r) - r;
}

static float sd_segment(float px, float py, float ax, float ay, float bx, float by) {
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = denom > 1e-6f ? clampf((pax * bax + pay * bay) / denom, 0.0f, 1.0f) : 0.0f;
    float dx = pax - bax * h;
    float dy = pay - bay * h;
    return sqrtf(dx * dx + dy * dy);
}

static SDL_Texture *bake_alpha_tex(SDL_Renderer *ren, int sz,
                                   float (*sdf_fn)(float u, float v, void *uData),
                                   void *uData) {
    uint32_t *pix = (uint32_t *)malloc((size_t)sz * (size_t)sz * 4);
    float px_w = 2.0f / (float)sz;
    for (int y = 0; y < sz; y++) {
        float v = ((float)y + 0.5f) / (float)sz * 2.0f - 1.0f;
        for (int x = 0; x < sz; x++) {
            float u = ((float)x + 0.5f) / (float)sz * 2.0f - 1.0f;
            float d = sdf_fn(u, v, uData);
            float a = clampf(0.5f - d / (px_w * 1.15f), 0.0f, 1.0f);
            uint32_t ua = (uint32_t)(a * 255.0f + 0.5f);
            pix[(size_t)y * (size_t)sz + (size_t)x] = (ua << 24) | 0x00FFFFFFu;
        }
    }
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888,
                                         SDL_TEXTUREACCESS_STATIC, sz, sz);
    SDL_UpdateTexture(tex, NULL, pix, sz * 4);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    free(pix);
    return tex;
}

static float sdf_circle_full(float u, float v, void *unused) {
    (void)unused;
    return sqrtf(u * u + v * v) - 0.96f;
}

static float sdf_ring(float u, float v, void *ratio_ptr) {
    float thick = *(const float *)ratio_ptr;
    float r = sqrtf(u * u + v * v);
    float outer = 0.96f;
    float inner = outer - thick;
    return fmaxf(r - outer, inner - r);
}

/* Crisp SVG-style vector icons baked via SDFs at 48x48 */
static float sdf_icon(float u, float v, void *id_ptr) {
    CMIconId id = *(const CMIconId *)id_ptr;
    const float sw = 0.075f; /* stroke half-width */
    float d = 10.0f;

    switch (id) {
        case CM_ICON_FOLDER:
        case CM_ICON_FOLDER_OPEN: {
            float body = sd_round_box(u, v + (id == CM_ICON_FOLDER_OPEN ? 0.14f : 0.10f),
                                      0.74f, id == CM_ICON_FOLDER_OPEN ? 0.48f : 0.50f, 0.13f);
            float tab  = sd_round_box(u + 0.36f, v + 0.40f, 0.38f, 0.22f, 0.10f);
            d = fminf(body, tab);
            if (id == CM_ICON_FOLDER_OPEN) {
                float cut = sd_segment(u, v, -0.50f, -0.04f, 0.50f, -0.04f) - 0.055f;
                d = fmaxf(d, -cut);
            }
            break;
        }
        case CM_ICON_FILE_CM: {
            float dia = (fabsf(u) + fabsf(v)) * 0.7071f - 0.54f;
            float inner = (fabsf(u) + fabsf(v)) * 0.7071f - 0.34f;
            float ring = fmaxf(dia, -inner);
            float dot = sqrtf(u * u + v * v) - 0.16f;
            d = fminf(ring, dot);
            break;
        }
        case CM_ICON_FILE_CODE: {
            float l1 = sd_segment(u, v, -0.28f, -0.36f, -0.68f, 0.0f) - sw;
            float l2 = sd_segment(u, v, -0.68f, 0.0f, -0.28f, 0.36f) - sw;
            float r1 = sd_segment(u, v, 0.28f, -0.36f, 0.68f, 0.0f) - sw;
            float r2 = sd_segment(u, v, 0.68f, 0.0f, 0.28f, 0.36f) - sw;
            float sl = sd_segment(u, v, -0.10f, 0.42f, 0.10f, -0.42f) - sw * 0.85f;
            d = fminf(fminf(fminf(l1, l2), fminf(r1, r2)), sl);
            break;
        }
        case CM_ICON_FILE_IMAGE: {
            float box = fabsf(sd_round_box(u, v, 0.72f, 0.58f, 0.14f)) - sw * 0.85f;
            float sun = sqrtf((u + 0.30f) * (u + 0.30f) + (v + 0.20f) * (v + 0.20f)) - 0.13f;
            float m1  = sd_segment(u, v, -0.52f, 0.40f, -0.06f, -0.05f) - sw * 0.8f;
            float m2  = sd_segment(u, v, -0.06f, -0.05f, 0.22f, 0.22f) - sw * 0.8f;
            float m3  = sd_segment(u, v, 0.10f, 0.10f, 0.35f, -0.18f) - sw * 0.8f;
            float m4  = sd_segment(u, v, 0.35f, -0.18f, 0.56f, 0.40f) - sw * 0.8f;
            d = fminf(fminf(box, sun), fminf(fminf(m1, m2), fminf(m3, m4)));
            break;
        }
        case CM_ICON_FILE_MEDIA: {
            float box = fabsf(sd_round_box(u, v, 0.74f, 0.58f, 0.14f)) - sw * 0.85f;
            float p1 = sd_segment(u, v, -0.16f, -0.26f, -0.16f, 0.26f) - sw * 0.9f;
            float p2 = sd_segment(u, v, -0.16f, -0.26f, 0.28f, 0.0f) - sw * 0.9f;
            float p3 = sd_segment(u, v, -0.16f, 0.26f, 0.28f, 0.0f) - sw * 0.9f;
            d = fminf(box, fminf(fminf(p1, p2), p3));
            break;
        }
        case CM_ICON_FILE_GENERIC: {
            float box = fabsf(sd_round_box(u, v, 0.56f, 0.72f, 0.12f)) - sw * 0.85f;
            float l1 = sd_segment(u, v, -0.30f, -0.24f, 0.30f, -0.24f) - sw * 0.7f;
            float l2 = sd_segment(u, v, -0.30f, 0.04f, 0.30f, 0.04f) - sw * 0.7f;
            float l3 = sd_segment(u, v, -0.30f, 0.32f, 0.14f, 0.32f) - sw * 0.7f;
            d = fminf(fminf(box, l1), fminf(l2, l3));
            break;
        }
        case CM_ICON_CHEVRON_RIGHT: {
            float a = sd_segment(u, v, -0.18f, -0.44f, 0.26f, 0.0f) - sw * 1.15f;
            float b = sd_segment(u, v, 0.26f, 0.0f, -0.18f, 0.44f) - sw * 1.15f;
            d = fminf(a, b);
            break;
        }
        case CM_ICON_CHEVRON_DOWN: {
            float a = sd_segment(u, v, -0.44f, -0.18f, 0.0f, 0.26f) - sw * 1.15f;
            float b = sd_segment(u, v, 0.0f, 0.26f, 0.44f, -0.18f) - sw * 1.15f;
            d = fminf(a, b);
            break;
        }
        case CM_ICON_NEW_FILE: {
            float box = fabsf(sd_round_box(u + 0.08f, v, 0.50f, 0.68f, 0.10f)) - sw * 0.8f;
            float p1 = sd_segment(u, v, 0.44f, -0.40f, 0.44f, 0.14f) - sw * 0.9f;
            float p2 = sd_segment(u, v, 0.17f, -0.13f, 0.71f, -0.13f) - sw * 0.9f;
            d = fminf(box, fminf(p1, p2));
            break;
        }
        case CM_ICON_NEW_FOLDER: {
            float body = fabsf(sd_round_box(u, v + 0.08f, 0.66f, 0.44f, 0.10f)) - sw * 0.8f;
            float p1 = sd_segment(u, v, 0.0f, -0.16f, 0.0f, 0.30f) - sw * 0.85f;
            float p2 = sd_segment(u, v, -0.23f, 0.07f, 0.23f, 0.07f) - sw * 0.85f;
            d = fminf(body, fminf(p1, p2));
            break;
        }
        case CM_ICON_RENAME: {
            float pen = sd_segment(u, v, -0.44f, 0.44f, 0.42f, -0.42f) - sw * 1.35f;
            float base = sd_segment(u, v, -0.56f, 0.62f, 0.56f, 0.62f) - sw * 0.8f;
            d = fminf(pen, base);
            break;
        }
        case CM_ICON_TRASH: {
            float lid = sd_segment(u, v, -0.56f, -0.42f, 0.56f, -0.42f) - sw * 0.9f;
            float hnd = sd_segment(u, v, -0.20f, -0.60f, 0.20f, -0.60f) - sw * 0.85f;
            float can = fabsf(sd_round_box(u, v - 0.16f, 0.42f, 0.52f, 0.08f)) - sw * 0.85f;
            float s1 = sd_segment(u, v, -0.14f, -0.12f, -0.14f, 0.42f) - sw * 0.65f;
            float s2 = sd_segment(u, v, 0.14f, -0.12f, 0.14f, 0.42f) - sw * 0.65f;
            d = fminf(fminf(lid, hnd), fminf(can, fminf(s1, s2)));
            break;
        }
        case CM_ICON_REFRESH: {
            float ang = atan2f(v, u);
            float rad = sqrtf(u * u + v * v);
            float arc = fabsf(rad - 0.54f) - sw;
            if (ang > -0.7f && ang < 0.35f) arc = 1.0f;
            float a1 = sd_segment(u, v, 0.44f, -0.34f, 0.58f, -0.02f) - sw * 0.9f;
            float a2 = sd_segment(u, v, 0.44f, -0.34f, 0.16f, -0.24f) - sw * 0.9f;
            d = fminf(arc, fminf(a1, a2));
            break;
        }
        case CM_ICON_EYE: {
            float top = fabsf(sqrtf(u * u + (v + 0.58f) * (v + 0.58f)) - 0.92f) - sw * 0.8f;
            float bot = fabsf(sqrtf(u * u + (v - 0.58f) * (v - 0.58f)) - 0.92f) - sw * 0.8f;
            float pupil = sqrtf(u * u + v * v) - 0.18f;
            d = fminf(fmaxf(fabsf(v) - 0.42f, fminf(top, bot)), pupil);
            break;
        }
        case CM_ICON_CODE: {
            float l1 = sd_segment(u, v, -0.30f, -0.40f, -0.74f, 0.0f) - sw * 1.05f;
            float l2 = sd_segment(u, v, -0.74f, 0.0f, -0.30f, 0.40f) - sw * 1.05f;
            float r1 = sd_segment(u, v, 0.30f, -0.40f, 0.74f, 0.0f) - sw * 1.05f;
            float r2 = sd_segment(u, v, 0.74f, 0.0f, 0.30f, 0.40f) - sw * 1.05f;
            float sl = sd_segment(u, v, -0.10f, 0.46f, 0.10f, -0.46f) - sw * 0.9f;
            d = fminf(fminf(fminf(l1, l2), fminf(r1, r2)), sl);
            break;
        }
        case CM_ICON_TIMELINE: {
            float b1 = sd_round_box(u + 0.20f, v + 0.42f, 0.52f, 0.12f, 0.06f);
            float b2 = sd_round_box(u - 0.14f, v, 0.58f, 0.12f, 0.06f);
            float b3 = sd_round_box(u + 0.02f, v - 0.42f, 0.46f, 0.12f, 0.06f);
            d = fminf(fminf(b1, b2), b3);
            break;
        }
        case CM_ICON_LAYERS: {
            float top = fabsf((fabsf(u) * 0.72f + fabsf(v + 0.28f) * 1.25f) - 0.54f) - sw * 0.7f;
            float mid = sd_segment(u, v, -0.62f, 0.12f, 0.0f, 0.42f) - sw * 0.85f;
            float mid2 = sd_segment(u, v, 0.0f, 0.42f, 0.62f, 0.12f) - sw * 0.85f;
            float bot = sd_segment(u, v, -0.62f, 0.42f, 0.0f, 0.72f) - sw * 0.85f;
            float bot2 = sd_segment(u, v, 0.0f, 0.72f, 0.62f, 0.42f) - sw * 0.85f;
            d = fminf(fminf(top, fminf(mid, mid2)), fminf(bot, bot2));
            break;
        }
        case CM_ICON_PLAY: {
            float ax = -0.34f, ay = -0.52f;
            float bx = -0.34f, by = 0.52f;
            float cx = 0.54f,  cy = 0.0f;
            float e1 = (u - ax) * (by - ay) - (v - ay) * (bx - ax);
            float e2 = (u - bx) * (cy - by) - (v - by) * (cx - bx);
            float e3 = (u - cx) * (ay - cy) - (v - cy) * (ax - cx);
            float ds = fminf(sd_segment(u, v, ax, ay, bx, by),
                       fminf(sd_segment(u, v, bx, by, cx, cy),
                             sd_segment(u, v, cx, cy, ax, ay)));
            bool inside = (e1 <= 0.0f && e2 <= 0.0f && e3 <= 0.0f) ||
                          (e1 >= 0.0f && e2 >= 0.0f && e3 >= 0.0f);
            d = inside ? -ds : ds;
            break;
        }
        case CM_ICON_PAUSE: {
            float l = sd_round_box(u + 0.28f, v, 0.16f, 0.54f, 0.06f);
            float r = sd_round_box(u - 0.28f, v, 0.16f, 0.54f, 0.06f);
            d = fminf(l, r);
            break;
        }
        case CM_ICON_STEP_BACK: {
            float bar = sd_round_box(u + 0.44f, v, 0.08f, 0.46f, 0.04f);
            float a = sd_segment(u, v, 0.38f, -0.40f, -0.18f, 0.0f) - sw * 1.1f;
            float b = sd_segment(u, v, -0.18f, 0.0f, 0.38f, 0.40f) - sw * 1.1f;
            d = fminf(bar, fminf(a, b));
            break;
        }
        case CM_ICON_STEP_FWD: {
            float bar = sd_round_box(u - 0.44f, v, 0.08f, 0.46f, 0.04f);
            float a = sd_segment(u, v, -0.38f, -0.40f, 0.18f, 0.0f) - sw * 1.1f;
            float b = sd_segment(u, v, 0.18f, 0.0f, -0.38f, 0.40f) - sw * 1.1f;
            d = fminf(bar, fminf(a, b));
            break;
        }
        case CM_ICON_CLOSE: {
            float a = sd_segment(u, v, -0.38f, -0.38f, 0.38f, 0.38f) - sw * 1.1f;
            float b = sd_segment(u, v, 0.38f, -0.38f, -0.38f, 0.38f) - sw * 1.1f;
            d = fminf(a, b);
            break;
        }
        case CM_ICON_PLUS: {
            float a = sd_segment(u, v, -0.46f, 0.0f, 0.46f, 0.0f) - sw * 1.15f;
            float b = sd_segment(u, v, 0.0f, -0.46f, 0.0f, 0.46f) - sw * 1.15f;
            d = fminf(a, b);
            break;
        }
        case CM_ICON_MINUS: {
            d = sd_segment(u, v, -0.46f, 0.0f, 0.46f, 0.0f) - sw * 1.15f;
            break;
        }
        case CM_ICON_PANEL_LEFT: {
            float box = fabsf(sd_round_box(u, v, 0.68f, 0.56f, 0.12f)) - sw * 0.85f;
            float div = sd_segment(u, v, -0.22f, -0.52f, -0.22f, 0.52f) - sw * 0.85f;
            d = fminf(box, div);
            break;
        }
        case CM_ICON_PANEL_RIGHT: {
            float box = fabsf(sd_round_box(u, v, 0.68f, 0.56f, 0.12f)) - sw * 0.85f;
            float div = sd_segment(u, v, 0.22f, -0.52f, 0.22f, 0.52f) - sw * 0.85f;
            d = fminf(box, div);
            break;
        }
        case CM_ICON_DIAMOND: {
            d = (fabsf(u) + fabsf(v)) * 0.7071f - 0.52f;
            break;
        }
        case CM_ICON_ERROR: {
            float ring = fabsf(sqrtf(u * u + v * v) - 0.66f) - sw * 0.9f;
            float stem = sd_segment(u, v, 0.0f, -0.32f, 0.0f, 0.10f) - sw * 0.95f;
            float dot  = sqrtf(u * u + (v - 0.34f) * (v - 0.34f)) - 0.09f;
            d = fminf(ring, fminf(stem, dot));
            break;
        }
        case CM_ICON_CHECK: {
            float a = sd_segment(u, v, -0.44f, 0.04f, -0.10f, 0.38f) - sw * 1.15f;
            float b = sd_segment(u, v, -0.10f, 0.38f, 0.48f, -0.34f) - sw * 1.15f;
            d = fminf(a, b);
            break;
        }
        default:
            d = 10.0f;
            break;
    }
    return d;
}

bool cm_clay_sdl_init(CMClaySDLRenderer *r, SDL_Renderer *ren, CMFontSystem *fonts, float dpi) {
    memset(r, 0, sizeof(*r));
    r->ren       = ren;
    r->fonts     = fonts;
    r->dpi_scale = dpi > 0.5f ? dpi : 1.0f;
    r->circle_full = bake_alpha_tex(ren, 64, sdf_circle_full, NULL);
    r->ring_last_ratio = 0.25f;
    r->ring_tex = bake_alpha_tex(ren, 64, sdf_ring, &r->ring_last_ratio);

    for (int i = 0; i < CM_ICON_COUNT; i++) {
        CMIconId id = (CMIconId)i;
        r->icons[i] = bake_alpha_tex(ren, 48, sdf_icon, &id);
    }
    return true;
}

void cm_clay_sdl_free(CMClaySDLRenderer *r) {
    if (!r) return;
    if (r->circle_full) SDL_DestroyTexture(r->circle_full);
    if (r->ring_tex) SDL_DestroyTexture(r->ring_tex);
    for (int i = 0; i < CM_ICON_COUNT; i++) {
        if (r->icons[i]) SDL_DestroyTexture(r->icons[i]);
    }
    memset(r, 0, sizeof(*r));
}

void cm_clay_sdl_set_dpi(CMClaySDLRenderer *r, float dpi) {
    if (r && dpi >= 0.5f) r->dpi_scale = dpi;
}

Clay_Dimensions cm_clay_measure_text(Clay_StringSlice text, Clay_TextElementConfig *cfg,
                                     void *userData) {
    CMFontSystem *fs = (CMFontSystem *)userData;
    float px = (cfg && cfg->fontSize > 0) ? (float)cfg->fontSize : 13.0f;
    int font_id = cfg ? (int)cfg->fontId : CM_FONT_UI;
    Clay_Dimensions dim;
    dim.width  = cm_font_measure(fs, font_id, px, text.chars, (size_t)text.length);
    dim.height = cm_font_line_height(fs, font_id, px);
    return dim;
}

void cm_draw_rounded_rect(CMClaySDLRenderer *r, float x, float y, float w, float h,
                          float radius, CMColor color) {
    if (w <= 0.0f || h <= 0.0f || color.a == 0) return;
    float dpi = r->dpi_scale;
    float px = x * dpi, py = y * dpi, pw = w * dpi, ph = h * dpi;
    float rad = radius * dpi;
    float max_r = fminf(pw, ph) * 0.5f;
    if (rad > max_r) rad = max_r;

    SDL_SetRenderDrawBlendMode(r->ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r->ren, color.r, color.g, color.b, color.a);

    if (rad < 1.0f || !r->circle_full) {
        SDL_FRect f = { px, py, pw, ph };
        SDL_RenderFillRectF(r->ren, &f);
        return;
    }

    /* Center cross strips */
    SDL_FRect mid = { px + rad, py, pw - rad * 2.0f, ph };
    SDL_FRect lft = { px, py + rad, rad, ph - rad * 2.0f };
    SDL_FRect rgt = { px + pw - rad, py + rad, rad, ph - rad * 2.0f };
    if (mid.w > 0.0f) SDL_RenderFillRectF(r->ren, &mid);
    if (lft.h > 0.0f) {
        SDL_RenderFillRectF(r->ren, &lft);
        SDL_RenderFillRectF(r->ren, &rgt);
    }

    /* 4 smooth anti-aliased corner quadrants from circle_full (64x64) */
    SDL_SetTextureColorMod(r->circle_full, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(r->circle_full, color.a);

    SDL_Rect s_tl = { 0, 0, 32, 32 };
    SDL_Rect s_tr = { 32, 0, 32, 32 };
    SDL_Rect s_bl = { 0, 32, 32, 32 };
    SDL_Rect s_br = { 32, 32, 32, 32 };

    SDL_FRect d_tl = { px, py, rad, rad };
    SDL_FRect d_tr = { px + pw - rad, py, rad, rad };
    SDL_FRect d_bl = { px, py + ph - rad, rad, rad };
    SDL_FRect d_br = { px + pw - rad, py + ph - rad, rad, rad };

    SDL_RenderCopyF(r->ren, r->circle_full, &s_tl, &d_tl);
    SDL_RenderCopyF(r->ren, r->circle_full, &s_tr, &d_tr);
    SDL_RenderCopyF(r->ren, r->circle_full, &s_bl, &d_bl);
    SDL_RenderCopyF(r->ren, r->circle_full, &s_br, &d_br);
}

void cm_draw_rounded_rect_grad(CMClaySDLRenderer *r, float x, float y, float w, float h,
                               float radius, CMColor c0, CMColor c1) {
    if (w <= 0.0f || h <= 0.0f) return;
    float dpi = r->dpi_scale;
    float px = x * dpi, py = y * dpi, pw = w * dpi, ph = h * dpi;
    SDL_Color sc0 = { c0.r, c0.g, c0.b, c0.a };
    SDL_Color sc1 = { c1.r, c1.g, c1.b, c1.a };
    SDL_SetRenderDrawBlendMode(r->ren, SDL_BLENDMODE_BLEND);

    if (radius >= 2.0f && pw > radius * dpi * 2.0f && ph > radius * dpi * 2.0f) {
        float rad = radius * dpi;
        cm_draw_rounded_rect(r, x, y, w * 0.5f, h, radius, c0);
        cm_draw_rounded_rect(r, x + w * 0.5f - radius, y, w * 0.5f + radius, h, radius, c1);
        float gx = px + rad * 0.6f;
        float gw = pw - rad * 1.2f;
        SDL_Vertex verts[4] = {
            { { gx, py }, sc0, { 0, 0 } },
            { { gx + gw, py }, sc1, { 0, 0 } },
            { { gx + gw, py + ph }, sc1, { 0, 0 } },
            { { gx, py + ph }, sc0, { 0, 0 } }
        };
        int indices[6] = { 0, 1, 2, 0, 2, 3 };
        SDL_RenderGeometry(r->ren, NULL, verts, 4, indices, 6);
        return;
    }

    SDL_Vertex verts[4] = {
        { { px, py }, sc0, { 0, 0 } },
        { { px + pw, py }, sc1, { 0, 0 } },
        { { px + pw, py + ph }, sc1, { 0, 0 } },
        { { px, py + ph }, sc0, { 0, 0 } }
    };
    int indices[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(r->ren, NULL, verts, 4, indices, 6);
}

void cm_draw_rounded_border(CMClaySDLRenderer *r, float x, float y, float w, float h,
                            float radius, float border_w, CMColor color) {
    if (w <= 0.0f || h <= 0.0f || border_w <= 0.0f || color.a == 0) return;
    float dpi = r->dpi_scale;
    float px = x * dpi, py = y * dpi, pw = w * dpi, ph = h * dpi;
    float bw = border_w * dpi;
    float rad = radius * dpi;
    float max_r = fminf(pw, ph) * 0.5f;
    if (rad > max_r) rad = max_r;

    SDL_SetRenderDrawBlendMode(r->ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r->ren, color.r, color.g, color.b, color.a);

    if (rad < 1.5f) {
        SDL_FRect top = { px, py, pw, bw };
        SDL_FRect bot = { px, py + ph - bw, pw, bw };
        SDL_FRect lft = { px, py + bw, bw, ph - bw * 2.0f };
        SDL_FRect rgt = { px + pw - bw, py + bw, bw, ph - bw * 2.0f };
        SDL_RenderFillRectF(r->ren, &top);
        SDL_RenderFillRectF(r->ren, &bot);
        if (lft.h > 0.0f) {
            SDL_RenderFillRectF(r->ren, &lft);
            SDL_RenderFillRectF(r->ren, &rgt);
        }
        return;
    }

    float ratio = clampf(bw / rad, 0.08f, 0.90f);
    if (fabsf(ratio - r->ring_last_ratio) > 0.06f) {
        if (r->ring_tex) SDL_DestroyTexture(r->ring_tex);
        r->ring_last_ratio = ratio;
        r->ring_tex = bake_alpha_tex(r->ren, 64, sdf_ring, &r->ring_last_ratio);
    }

    SDL_FRect top = { px + rad, py, pw - rad * 2.0f, bw };
    SDL_FRect bot = { px + rad, py + ph - bw, pw - rad * 2.0f, bw };
    SDL_FRect lft = { px, py + rad, bw, ph - rad * 2.0f };
    SDL_FRect rgt = { px + pw - bw, py + rad, bw, ph - rad * 2.0f };
    if (top.w > 0.0f) {
        SDL_RenderFillRectF(r->ren, &top);
        SDL_RenderFillRectF(r->ren, &bot);
    }
    if (lft.h > 0.0f) {
        SDL_RenderFillRectF(r->ren, &lft);
        SDL_RenderFillRectF(r->ren, &rgt);
    }

    if (r->ring_tex) {
        SDL_SetTextureColorMod(r->ring_tex, color.r, color.g, color.b);
        SDL_SetTextureAlphaMod(r->ring_tex, color.a);
        SDL_Rect s_tl = { 0, 0, 32, 32 };
        SDL_Rect s_tr = { 32, 0, 32, 32 };
        SDL_Rect s_bl = { 0, 32, 32, 32 };
        SDL_Rect s_br = { 32, 32, 32, 32 };
        SDL_FRect d_tl = { px, py, rad, rad };
        SDL_FRect d_tr = { px + pw - rad, py, rad, rad };
        SDL_FRect d_bl = { px, py + ph - rad, rad, rad };
        SDL_FRect d_br = { px + pw - rad, py + ph - rad, rad, rad };
        SDL_RenderCopyF(r->ren, r->ring_tex, &s_tl, &d_tl);
        SDL_RenderCopyF(r->ren, r->ring_tex, &s_tr, &d_tr);
        SDL_RenderCopyF(r->ren, r->ring_tex, &s_bl, &d_bl);
        SDL_RenderCopyF(r->ren, r->ring_tex, &s_br, &d_br);
    }
}

void cm_draw_circle(CMClaySDLRenderer *r, float cx, float cy, float rad, CMColor color) {
    if (!r->circle_full || rad <= 0.0f || color.a == 0) return;
    float dpi = r->dpi_scale;
    SDL_SetTextureColorMod(r->circle_full, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(r->circle_full, color.a);
    SDL_FRect dst = { (cx - rad) * dpi, (cy - rad) * dpi, rad * 2.0f * dpi, rad * 2.0f * dpi };
    SDL_RenderCopyF(r->ren, r->circle_full, NULL, &dst);
}

void cm_draw_icon(CMClaySDLRenderer *r, CMIconId id, float x, float y, float size, CMColor color) {
    if (id < 0 || id >= CM_ICON_COUNT || !r->icons[id] || color.a == 0) return;
    float dpi = r->dpi_scale;
    SDL_SetTextureColorMod(r->icons[id], color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(r->icons[id], color.a);
    SDL_FRect dst = { x * dpi, y * dpi, size * dpi, size * dpi };
    SDL_RenderCopyF(r->ren, r->icons[id], NULL, &dst);
}

void cm_draw_line_aa(CMClaySDLRenderer *r, float x0, float y0, float x1, float y1,
                     float thickness, CMColor color) {
    float dpi = r->dpi_scale;
    float dx = (x1 - x0) * dpi;
    float dy = (y1 - y0) * dpi;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float hw = thickness * dpi * 0.5f;
    float nx = (-dy / len) * hw;
    float ny = (dx / len) * hw;
    SDL_Color sc = { color.r, color.g, color.b, color.a };
    SDL_Vertex v[4] = {
        { { x0 * dpi + nx, y0 * dpi + ny }, sc, { 0, 0 } },
        { { x1 * dpi + nx, y1 * dpi + ny }, sc, { 0, 0 } },
        { { x1 * dpi - nx, y1 * dpi - ny }, sc, { 0, 0 } },
        { { x0 * dpi - nx, y0 * dpi - ny }, sc, { 0, 0 } }
    };
    int idx[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_SetRenderDrawBlendMode(r->ren, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r->ren, NULL, v, 4, idx, 6);
}

static CMColor clay_to_cm(Clay_Color c) {
    return cm_rgba(
        (uint8_t)clampf(c.r, 0.0f, 255.0f),
        (uint8_t)clampf(c.g, 0.0f, 255.0f),
        (uint8_t)clampf(c.b, 0.0f, 255.0f),
        (uint8_t)clampf(c.a, 0.0f, 255.0f)
    );
}

static void push_clip(CMClaySDLRenderer *r, Clay_BoundingBox bb) {
    float dpi = r->dpi_scale;
    SDL_Rect rc = {
        (int)floorf(bb.x * dpi),
        (int)floorf(bb.y * dpi),
        (int)ceilf(bb.width * dpi),
        (int)ceilf(bb.height * dpi)
    };
    if (r->clip_depth > 0) {
        SDL_Rect prev = r->clip_stack[r->clip_depth - 1];
        SDL_Rect inter;
        if (!SDL_IntersectRect(&prev, &rc, &inter)) {
            inter.x = prev.x;
            inter.y = prev.y;
            inter.w = 0;
            inter.h = 0;
        }
        rc = inter;
    }
    if (r->clip_depth < 32) {
        r->clip_stack[r->clip_depth++] = rc;
    }
    SDL_RenderSetClipRect(r->ren, &rc);
}

static void pop_clip(CMClaySDLRenderer *r) {
    if (r->clip_depth > 0) r->clip_depth--;
    if (r->clip_depth > 0) {
        SDL_RenderSetClipRect(r->ren, &r->clip_stack[r->clip_depth - 1]);
    } else {
        SDL_RenderSetClipRect(r->ren, NULL);
    }
}

void cm_clay_sdl_render(CMClaySDLRenderer *r, Clay_RenderCommandArray cmds,
                        CMCustomDrawFn custom_cb, void *custom_ctx) {
    r->clip_depth = 0;
    SDL_RenderSetClipRect(r->ren, NULL);

    for (int32_t i = 0; i < cmds.length; i++) {
        Clay_RenderCommand *cmd = Clay_RenderCommandArray_Get(&cmds, i);
        Clay_BoundingBox bb = cmd->boundingBox;

        switch (cmd->commandType) {
            case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
                Clay_RectangleRenderData *rd = &cmd->renderData.rectangle;
                float rad = rd->cornerRadius.topLeft;
                cm_draw_rounded_rect(r, bb.x, bb.y, bb.width, bb.height,
                                     rad, clay_to_cm(rd->backgroundColor));
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_BORDER: {
                Clay_BorderRenderData *bd = &cmd->renderData.border;
                CMColor col = clay_to_cm(bd->color);
                float rad = bd->cornerRadius.topLeft;
                if (bd->width.left == bd->width.right &&
                    bd->width.left == bd->width.top &&
                    bd->width.left == bd->width.bottom &&
                    bd->width.left > 0) {
                    cm_draw_rounded_border(r, bb.x, bb.y, bb.width, bb.height,
                                           rad, (float)bd->width.left, col);
                } else {
                    float dpi = r->dpi_scale;
                    SDL_SetRenderDrawBlendMode(r->ren, SDL_BLENDMODE_BLEND);
                    SDL_SetRenderDrawColor(r->ren, col.r, col.g, col.b, col.a);
                    if (bd->width.top > 0) {
                        SDL_FRect f = { bb.x * dpi, bb.y * dpi, bb.width * dpi, bd->width.top * dpi };
                        SDL_RenderFillRectF(r->ren, &f);
                    }
                    if (bd->width.bottom > 0) {
                        SDL_FRect f = { bb.x * dpi, (bb.y + bb.height - bd->width.bottom) * dpi,
                                        bb.width * dpi, bd->width.bottom * dpi };
                        SDL_RenderFillRectF(r->ren, &f);
                    }
                    if (bd->width.left > 0) {
                        SDL_FRect f = { bb.x * dpi, bb.y * dpi, bd->width.left * dpi, bb.height * dpi };
                        SDL_RenderFillRectF(r->ren, &f);
                    }
                    if (bd->width.right > 0) {
                        SDL_FRect f = { (bb.x + bb.width - bd->width.right) * dpi, bb.y * dpi,
                                        bd->width.right * dpi, bb.height * dpi };
                        SDL_RenderFillRectF(r->ren, &f);
                    }
                }
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_TEXT: {
                Clay_TextRenderData *td = &cmd->renderData.text;
                cm_font_draw(r->fonts, (int)td->fontId, (float)td->fontSize,
                             bb.x, bb.y, td->stringContents.chars,
                             (size_t)td->stringContents.length,
                             clay_to_cm(td->textColor));
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START: {
                push_clip(r, bb);
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END: {
                pop_clip(r);
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_CUSTOM: {
                const CMCustomPayload *p = (const CMCustomPayload *)cmd->renderData.custom.customData;
                if (p && p->kind == CM_CUSTOM_ICON) {
                    float sz = fminf(bb.width, bb.height);
                    float ix = bb.x + (bb.width - sz) * 0.5f;
                    float iy = bb.y + (bb.height - sz) * 0.5f;
                    cm_draw_icon(r, p->icon, ix, iy, sz, p->color);
                } else if (p && custom_cb) {
                    SDL_FRect lbox = { bb.x, bb.y, bb.width, bb.height };
                    custom_cb(r, lbox, p, custom_ctx);
                }
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_IMAGE: {
                SDL_Texture *tex = (SDL_Texture *)cmd->renderData.image.imageData;
                if (tex) {
                    float dpi = r->dpi_scale;
                    SDL_FRect dst = { bb.x * dpi, bb.y * dpi, bb.width * dpi, bb.height * dpi };
                    SDL_RenderCopyF(r->ren, tex, NULL, &dst);
                }
                break;
            }
            default:
                break;
        }
    }
    SDL_RenderSetClipRect(r->ren, NULL);
}

#endif
