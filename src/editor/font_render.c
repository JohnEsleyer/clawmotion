#ifdef HAVE_SDL2

#include <stddef.h>
#include <stdint.h>
#include "stb_truetype.h"

#include "editor/font_render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIRST_CP 32
#define NUM_CP   95
#define ATLAS_W  1024
#define ATLAS_H  512

typedef struct {
    float x0, y0, x1, y1; /* pixel box in atlas */
    float xoff, yoff;     /* offset from pen/baseline */
    float xadv;
} CMGlyphInfo;

struct CMFontAtlas {
    int          font_id;
    int          phys_px;
    stbtt_fontinfo info;
    float        scale;
    float        ascent;
    float        descent;
    float        line_gap;
    float        line_height;
    float        mono_adv;
    SDL_Texture *tex;
    CMGlyphInfo  glyphs[NUM_CP];
};

static const char *UI_FONT_CANDIDATES[] = {
    /* macOS */
    "/System/Library/Fonts/SFNS.ttf",
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "/System/Library/Fonts/Helvetica.ttc",
    "/Library/Fonts/Inter-Regular.ttf",
    /* Linux */
    "/usr/share/fonts/truetype/inter/Inter-Regular.ttf",
    "/usr/share/fonts/opentype/inter/Inter-Regular.otf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    /* Windows / WSL */
    "/mnt/c/Windows/Fonts/segoeui.ttf",
    "/mnt/c/Windows/Fonts/arial.ttf",
    NULL
};

static const char *MONO_FONT_CANDIDATES[] = {
    /* macOS */
    "/System/Library/Fonts/SFNSMono.ttf",
    "/System/Library/Fonts/Menlo.ttc",
    "/System/Library/Fonts/Supplemental/Courier New.ttf",
    "/Library/Fonts/JetBrainsMono-Regular.ttf",
    /* Linux */
    "/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf",
    "/usr/share/fonts/truetype/firacode/FiraCode-Regular.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
    "/usr/share/fonts/truetype/liberation2/LiberationMono-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
    "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf",
    "/usr/share/fonts/truetype/freefont/FreeMono.ttf",
    "/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf",
    "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
    "/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
    /* Windows / WSL */
    "/mnt/c/Windows/Fonts/consola.ttf",
    "/mnt/c/Windows/Fonts/cour.ttf",
    NULL
};

static uint8_t *load_font_file(const char *path, size_t *out_len) {
    if (!path || !*path) return NULL;
    char *raw = cm_read_file(path, out_len);
    return (uint8_t *)raw;
}

static bool discover_font(int font_id, uint8_t **out_data, size_t *out_len) {
    const char *env_name = (font_id == CM_FONT_UI) ? "CLAWMOTION_UI_FONT" : "CLAWMOTION_MONO_FONT";
    const char *env_path = getenv(env_name);
    if (env_path && *env_path) {
        uint8_t *d = load_font_file(env_path, out_len);
        if (d) {
            *out_data = d;
            return true;
        }
    }

    const char **cands = (font_id == CM_FONT_UI) ? UI_FONT_CANDIDATES : MONO_FONT_CANDIDATES;
    for (int i = 0; cands[i]; i++) {
        if (cm_file_exists(cands[i])) {
            uint8_t *d = load_font_file(cands[i], out_len);
            if (d) {
                int off = stbtt_GetFontOffsetForIndex(d, 0);
                stbtt_fontinfo tmp;
                if (off >= 0 && stbtt_InitFont(&tmp, d, off)) {
                    *out_data = d;
                    return true;
                }
                free(d);
            }
        }
    }

    /* Fallback: if mono wasn't found, reuse UI font */
    if (font_id == CM_FONT_MONO) {
        return discover_font(CM_FONT_UI, out_data, out_len);
    }
    return false;
}

static void atlas_free(CMFontAtlas *a) {
    if (a->tex) SDL_DestroyTexture(a->tex);
    a->tex = NULL;
}

static void clear_atlases(CMFontSystem *fs) {
    for (size_t i = 0; i < fs->atlas_count; i++) atlas_free(&fs->atlases[i]);
    fs->atlas_count = 0;
}

bool cm_font_sys_init(CMFontSystem *fs, SDL_Renderer *ren, float dpi_scale) {
    memset(fs, 0, sizeof(*fs));
    fs->ren       = ren;
    fs->dpi_scale = dpi_scale > 0.5f ? dpi_scale : 1.0f;

    if (!discover_font(CM_FONT_UI, &fs->ttf_data[CM_FONT_UI], &fs->ttf_len[CM_FONT_UI])) {
        fprintf(stderr, "clawmotion: warning: no system UI TrueType font found; "
                        "set CLAWMOTION_UI_FONT=/path/to/font.ttf\n");
    }
    if (!discover_font(CM_FONT_MONO, &fs->ttf_data[CM_FONT_MONO], &fs->ttf_len[CM_FONT_MONO])) {
        fprintf(stderr, "clawmotion: warning: no system Monospace TrueType font found; "
                        "set CLAWMOTION_MONO_FONT=/path/to/mono.ttf\n");
    }
    return fs->ttf_data[CM_FONT_UI] != NULL || fs->ttf_data[CM_FONT_MONO] != NULL;
}

void cm_font_sys_free(CMFontSystem *fs) {
    if (!fs) return;
    clear_atlases(fs);
    free(fs->atlases);
    for (int i = 0; i < CM_FONT_COUNT; i++) free(fs->ttf_data[i]);
    memset(fs, 0, sizeof(*fs));
}

void cm_font_sys_set_dpi(CMFontSystem *fs, float dpi_scale) {
    if (!fs || dpi_scale < 0.5f) return;
    if (fabsf(fs->dpi_scale - dpi_scale) > 0.05f) {
        fs->dpi_scale = dpi_scale;
        clear_atlases(fs);
    }
}

static CMFontAtlas *get_atlas(CMFontSystem *fs, int font_id, float logical_px) {
    if (font_id < 0 || font_id >= CM_FONT_COUNT) font_id = CM_FONT_UI;
    if (!fs->ttf_data[font_id]) font_id = (font_id == CM_FONT_UI) ? CM_FONT_MONO : CM_FONT_UI;
    if (!fs->ttf_data[font_id]) return NULL;

    int phys_px = (int)roundf(logical_px * fs->dpi_scale);
    if (phys_px < 8) phys_px = 8;
    if (phys_px > 96) phys_px = 96;

    for (size_t i = 0; i < fs->atlas_count; i++) {
        if (fs->atlases[i].font_id == font_id && fs->atlases[i].phys_px == phys_px) {
            return &fs->atlases[i];
        }
    }

    if (fs->atlas_count >= fs->atlas_cap) {
        size_t nc = fs->atlas_cap ? fs->atlas_cap * 2 : 8;
        fs->atlases = (CMFontAtlas *)realloc(fs->atlases, nc * sizeof(CMFontAtlas));
        fs->atlas_cap = nc;
    }

    CMFontAtlas *a = &fs->atlases[fs->atlas_count++];
    memset(a, 0, sizeof(*a));
    a->font_id = font_id;
    a->phys_px = phys_px;

    int off = stbtt_GetFontOffsetForIndex(fs->ttf_data[font_id], 0);
    if (!stbtt_InitFont(&a->info, fs->ttf_data[font_id], off)) {
        fs->atlas_count--;
        return NULL;
    }

    a->scale = stbtt_ScaleForPixelHeight(&a->info, (float)phys_px);
    int asc = 0, desc = 0, gap = 0;
    stbtt_GetFontVMetrics(&a->info, &asc, &desc, &gap);
    a->ascent      = (float)asc * a->scale;
    a->descent     = (float)desc * a->scale;
    a->line_gap    = (float)gap * a->scale;
    a->line_height = a->ascent - a->descent + a->line_gap;

    int adv_m = 0, lsb_m = 0;
    stbtt_GetCodepointHMetrics(&a->info, 'M', &adv_m, &lsb_m);
    a->mono_adv = (float)adv_m * a->scale;

    int atlas_h = (phys_px > 36) ? 1024 : ATLAS_H;
    uint8_t *alpha = (uint8_t *)calloc((size_t)ATLAS_W * (size_t)atlas_h, 1);

    int pen_x = 2, pen_y = 2, shelf_h = 0;
    for (int i = 0; i < NUM_CP; i++) {
        int cp = FIRST_CP + i;
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&a->info, cp, &adv, &lsb);

        int ix0 = 0, iy0 = 0, ix1 = 0, iy1 = 0;
        stbtt_GetCodepointBitmapBox(&a->info, cp, a->scale, a->scale, &ix0, &iy0, &ix1, &iy1);
        int gw = ix1 - ix0;
        int gh = iy1 - iy0;

        if (gw > 0 && gh > 0) {
            if (pen_x + gw + 2 >= ATLAS_W) {
                pen_x = 2;
                pen_y += shelf_h + 2;
                shelf_h = 0;
            }
            if (pen_y + gh + 2 < atlas_h) {
                stbtt_MakeCodepointBitmap(
                    &a->info,
                    alpha + (size_t)pen_y * ATLAS_W + (size_t)pen_x,
                    gw, gh, ATLAS_W, a->scale, a->scale, cp
                );
                a->glyphs[i].x0 = (float)pen_x;
                a->glyphs[i].y0 = (float)pen_y;
                a->glyphs[i].x1 = (float)(pen_x + gw);
                a->glyphs[i].y1 = (float)(pen_y + gh);
                a->glyphs[i].xoff = (float)ix0;
                a->glyphs[i].yoff = (float)iy0;
                pen_x += gw + 2;
                if (gh > shelf_h) shelf_h = gh;
            }
        }
        a->glyphs[i].xadv = (float)adv * a->scale;
    }

    /* Convert alpha mask to white-RGB + gamma-smoothed alpha RGBA texture */
    size_t npix = (size_t)ATLAS_W * (size_t)atlas_h;
    uint32_t *rgba = (uint32_t *)malloc(npix * 4);
    for (size_t i = 0; i < npix; i++) {
        float al = (float)alpha[i] / 255.0f;
        /* Subtle stem-darkening gamma curve for browser-like crispness on dark backgrounds */
        al = powf(al, 0.86f);
        uint32_t ua = (uint32_t)(al * 255.0f + 0.5f);
        if (ua > 255) ua = 255;
        rgba[i] = (ua << 24) | 0x00FFFFFFu;
    }
    free(alpha);

    a->tex = SDL_CreateTexture(fs->ren, SDL_PIXELFORMAT_ABGR8888,
                               SDL_TEXTUREACCESS_STATIC, ATLAS_W, atlas_h);
    if (a->tex) {
        SDL_UpdateTexture(a->tex, NULL, rgba, ATLAS_W * 4);
        SDL_SetTextureBlendMode(a->tex, SDL_BLENDMODE_BLEND);
    }
    free(rgba);
    return a;
}

float cm_font_line_height(CMFontSystem *fs, int font_id, float logical_px) {
    CMFontAtlas *a = get_atlas(fs, font_id, logical_px);
    if (!a) return logical_px * 1.35f;
    return a->line_height / fs->dpi_scale;
}

float cm_font_mono_advance(CMFontSystem *fs, float logical_px) {
    CMFontAtlas *a = get_atlas(fs, CM_FONT_MONO, logical_px);
    if (!a) return logical_px * 0.6f;
    return a->mono_adv / fs->dpi_scale;
}

float cm_font_measure(CMFontSystem *fs, int font_id, float logical_px,
                      const char *text, size_t len) {
    if (!fs || !text || len == 0) return 0.0f;
    CMFontAtlas *a = get_atlas(fs, font_id, logical_px);
    if (!a) return (float)len * logical_px * 0.55f;

    float w = 0.0f;
    int prev = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < FIRST_CP || ch >= FIRST_CP + NUM_CP) ch = '?';
        if (prev && font_id == CM_FONT_UI) {
            w += (float)stbtt_GetCodepointKernAdvance(&a->info, prev, ch) * a->scale;
        }
        w += a->glyphs[ch - FIRST_CP].xadv;
        prev = ch;
    }
    return w / fs->dpi_scale;
}

void cm_font_draw(CMFontSystem *fs, int font_id, float logical_px,
                  float x, float y, const char *text, size_t len, CMColor color) {
    if (!fs || !text || len == 0 || color.a == 0) return;
    CMFontAtlas *a = get_atlas(fs, font_id, logical_px);
    if (!a || !a->tex) return;

    SDL_SetTextureColorMod(a->tex, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(a->tex, color.a);

    float dpi = fs->dpi_scale;
    float pen_x = roundf(x * dpi);
    float base_y = roundf(y * dpi + a->ascent);
    int prev = 0;

    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < FIRST_CP || ch >= FIRST_CP + NUM_CP) ch = '?';
        if (prev && font_id == CM_FONT_UI) {
            pen_x += (float)stbtt_GetCodepointKernAdvance(&a->info, prev, ch) * a->scale;
        }
        const CMGlyphInfo *g = &a->glyphs[ch - FIRST_CP];
        float gw = g->x1 - g->x0;
        float gh = g->y1 - g->y0;
        if (gw > 0.0f && gh > 0.0f) {
            SDL_Rect src = { (int)g->x0, (int)g->y0, (int)gw, (int)gh };
            SDL_FRect dst = {
                floorf(pen_x + g->xoff + 0.5f),
                floorf(base_y + g->yoff + 0.5f),
                gw,
                gh
            };
            SDL_RenderCopyF(fs->ren, a->tex, &src, &dst);
        }
        pen_x += g->xadv;
        prev = ch;
    }
}

#endif
