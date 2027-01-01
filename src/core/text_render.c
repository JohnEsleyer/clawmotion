#include "core/text_render.h"
#include "editor/font8x8.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct {
    uint8_t      *data;
    size_t        len;
    stbtt_fontinfo info;
    bool          tried;
    bool          loaded;
} CMFontFace;

static CMFontFace g_faces[3];

static const char *FONT_CANDIDATES[3][16] = {
    /* CM_TEXT_REGULAR */
    {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/open-sans/OpenSans-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
        "/mnt/c/Windows/Fonts/arial.ttf",
        NULL
    },
    /* CM_TEXT_BOLD */
    {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSansBold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/truetype/open-sans/OpenSans-Bold.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-B.ttf",
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
        "/mnt/c/Windows/Fonts/arialbd.ttf",
        NULL
    },
    /* CM_TEXT_MONO */
    {
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/freefont/FreeMono.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
        "/System/Library/Fonts/Menlo.ttc",
        "/System/Library/Fonts/Supplemental/Courier New.ttf",
        "/mnt/c/Windows/Fonts/consola.ttf",
        NULL
    }
};

static const char *font_env_override(int style) {
    if (style == CM_TEXT_MONO) {
        const char *e = getenv("CLAWMOTION_MONO_FONT");
        if (e && *e) return e;
        return NULL;
    }
    if (style == CM_TEXT_BOLD) {
        const char *e = getenv("CLAWMOTION_BOLD_FONT");
        if (e && *e) return e;
    }
    const char *e = getenv("CLAWMOTION_UI_FONT");
    if (e && *e) return e;
    return NULL;
}

static bool load_face_from_path(CMFontFace *face, const char *path) {
    size_t len = 0;
    char *raw = cm_read_file(path, &len);
    if (!raw || len < 4) {
        free(raw);
        return false;
    }
    int off = stbtt_GetFontOffsetForIndex((const unsigned char *)raw, 0);
    if (off < 0 || !stbtt_InitFont(&face->info, (const unsigned char *)raw, off)) {
        free(raw);
        return false;
    }
    face->data = (uint8_t *)raw;
    face->len  = len;
    face->loaded = true;
    return true;
}

static CMFontFace *get_face(CMTextStyle style) {
    int idx = (int)style;
    if (idx < 0 || idx > 2) idx = 0;
    CMFontFace *face = &g_faces[idx];
    if (face->tried) return face->loaded ? face : NULL;
    face->tried = true;

    const char *ov = font_env_override(idx);
    if (ov && load_face_from_path(face, ov)) return face;

    const char **cands = FONT_CANDIDATES[idx];
    for (int i = 0; cands[i]; i++) {
        if (load_face_from_path(face, cands[i])) return face;
    }

    /* Fall back to regular if bold/mono is unavailable. */
    if (idx != 0 && g_faces[0].loaded) return &g_faces[0];
    if (idx != 0) {
        CMFontFace *reg = get_face(CM_TEXT_REGULAR);
        if (reg) return reg;
    }
    return NULL;
}

int cm_text_loaded_fonts(void) {
    for (int i = 0; i < 3; i++) get_face((CMTextStyle)i);
    int n = 0;
    for (int i = 0; i < 3; i++) if (g_faces[i].loaded) n++;
    return n;
}

static uint32_t utf8_next(const char **pp) {
    const unsigned char *p = (const unsigned char *)*pp;
    if (!*p) return 0;
    uint32_t cp = *p++;
    if (cp < 0x80) { /* ascii */ }
    else if ((cp & 0xE0) == 0xC0 && p[0]) {
        cp = ((cp & 0x1F) << 6) | (p[0] & 0x3F); p++;
    } else if ((cp & 0xF0) == 0xE0 && p[0] && p[1]) {
        cp = ((cp & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2;
    } else if ((cp & 0xF8) == 0xF0 && p[0] && p[1] && p[2]) {
        cp = ((cp & 0x07) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3;
    } else {
        cp = '?';
    }
    *pp = (const char *)p;
    return cp;
}

typedef struct {
    uint8_t *mask;
    int      w, h;
    int      pad;
} CMMask;

static void mask_free(CMMask *m) {
    free(m->mask);
    m->mask = NULL;
}

static void mask_stamp_glyph(uint8_t *dst, int dw, int dh,
                             const uint8_t *glyph, int gw, int gh,
                             int ox, int oy) {
    for (int gy = 0; gy < gh; gy++) {
        int y = oy + gy;
        if (y < 0 || y >= dh) continue;
        for (int gx = 0; gx < gw; gx++) {
            int x = ox + gx;
            if (x < 0 || x >= dw) continue;
            uint8_t v = glyph[(size_t)gy * (size_t)gw + (size_t)gx];
            uint8_t *d = &dst[(size_t)y * (size_t)dw + (size_t)x];
            if (v > *d) *d = v;
        }
    }
}

static bool build_ttf_mask(CMFontFace *face, const char *text, double px_size,
                           CMMask *out) {
    double scale = stbtt_ScaleForPixelHeight(&face->info, (float)px_size);
    if (scale <= 0.0) return false;
    int ascent = 0, descent = 0, line_gap = 0;
    stbtt_GetFontVMetrics(&face->info, &ascent, &descent, &line_gap);

    /* Count lines and measure width. */
    int line_count = 1;
    for (const char *p = text; *p; p++) if (*p == '\n') line_count++;

    double max_w = 0.0;
    const char *p = text;
    for (int li = 0; li < line_count; li++) {
        double pen = 0.0;
        int prev = -1;
        while (*p && *p != '\n') {
            uint32_t cp = utf8_next(&p);
            if (cp < 32) cp = ' ';
            if (cp > 126 && cp < 0xA0) cp = '?';
            if (prev >= 0) {
                pen += stbtt_GetCodepointKernAdvance(&face->info, prev, (int)cp) * scale;
            }
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&face->info, (int)cp, &adv, &lsb);
            pen += adv * scale;
            prev = (int)cp;
        }
        if (pen > max_w) max_w = pen;
        if (*p == '\n') p++;
    }

    double line_h = (double)(ascent - descent) * scale;
    if (line_count > 1) line_h *= 1.12;
    int pad = 2;
    int mw = (int)ceil(max_w) + pad * 2 + 2;
    int mh = (int)ceil(line_h * (double)line_count) + pad * 2 + 2;
    if (mw < 1) mw = 1;
    if (mh < 1) mh = 1;
    uint8_t *mask = (uint8_t *)calloc((size_t)mw * (size_t)mh, 1);
    if (!mask) return false;

    p = text;
    for (int li = 0; li < line_count; li++) {
        /* Measure this line to center it horizontally. */
        double line_pen = 0.0;
        const char *scan = p;
        int prev = -1;
        while (*scan && *scan != '\n') {
            uint32_t cp = utf8_next(&scan);
            if (cp < 32) cp = ' ';
            if (cp > 126 && cp < 0xA0) cp = '?';
            if (prev >= 0) line_pen += stbtt_GetCodepointKernAdvance(&face->info, prev, (int)cp) * scale;
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&face->info, (int)cp, &adv, &lsb);
            line_pen += adv * scale;
            prev = (int)cp;
        }
        double pen = pad + (max_w - line_pen) * 0.5;
        double baseline = pad + (double)ascent * scale + (double)li * line_h;
        prev = -1;
        while (*p && *p != '\n') {
            uint32_t cp = utf8_next(&p);
            if (cp < 32) cp = ' ';
            if (cp > 126 && cp < 0xA0) cp = '?';
            if (prev >= 0) pen += stbtt_GetCodepointKernAdvance(&face->info, prev, (int)cp) * scale;
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&face->info, (int)cp, &adv, &lsb);

            int gw = 0, gh = 0, gxoff = 0, gyoff = 0;
            unsigned char *gb = stbtt_GetCodepointBitmap(&face->info,
                                                         (float)scale, (float)scale,
                                                         (int)cp, &gw, &gh, &gxoff, &gyoff);
            if (gb && gw > 0 && gh > 0) {
                int ox = (int)floor(pen + gxoff);
                int oy = (int)floor(baseline + gyoff);
                mask_stamp_glyph(mask, mw, mh, gb, gw, gh, ox, oy);
                stbtt_FreeBitmap(gb, NULL);
            }
            pen += adv * scale;
            prev = (int)cp;
        }
        if (*p == '\n') p++;
    }

    out->mask = mask;
    out->w = mw;
    out->h = mh;
    out->pad = pad;
    return true;
}

static bool build_bitmap_mask(const char *text, double px_size, CMMask *out) {
    /* Fallback using built-in 8x8 bitmap font (supports newlines). */
    int max_len = 0, line_count = 1, cur = 0;
    for (const char *p = text; *p; p++) {
        if (*p == '\n') {
            if (cur > max_len) max_len = cur;
            cur = 0;
            line_count++;
        } else {
            cur++;
        }
    }
    if (cur > max_len) max_len = cur;
    if (max_len < 1) max_len = 1;
    double cell = px_size / 8.0;
    int pad = 2;
    int mw = (int)ceil(max_len * 8.0 * cell) + pad * 2 + 2;
    int mh = (int)ceil(line_count * 9.0 * cell) + pad * 2 + 2;
    if (mw < 1) mw = 1;
    if (mh < 1) mh = 1;
    uint8_t *mask = (uint8_t *)calloc((size_t)mw * (size_t)mh, 1);
    if (!mask) return false;

    const char *p = text;
    for (int li = 0; li < line_count; li++) {
        double cx = pad;
        double base_y = pad + (double)li * 9.0 * cell;
        while (*p && *p != '\n') {
            unsigned char ch = (unsigned char)*p++;
            if (ch < 32 || ch > 126) ch = '?';
            const uint8_t *glyph = CM_FONT8X8[ch - 32];
            for (int row = 0; row < 8; row++) {
                uint8_t bits = glyph[row];
                for (int col = 0; col < 8; col++) {
                    if (!(bits & (0x80 >> col))) continue;
                    double gx0 = cx + (double)col * cell;
                    double gy0 = base_y + (double)row * cell;
                    int x0 = (int)floor(gx0), x1 = (int)ceil(gx0 + cell);
                    int y0 = (int)floor(gy0), y1 = (int)ceil(gy0 + cell);
                    for (int y = y0; y < y1; y++) {
                        if (y < 0 || y >= mh) continue;
                        for (int x = x0; x < x1; x++) {
                            if (x < 0 || x >= mw) continue;
                            mask[(size_t)y * (size_t)mw + (size_t)x] = 255;
                        }
                    }
                }
            }
            cx += 8.0 * cell;
        }
        if (*p == '\n') p++;
    }
    out->mask = mask;
    out->w = mw;
    out->h = mh;
    out->pad = pad;
    return true;
}

static void box_blur_h(uint8_t *src, uint8_t *dst, int w, int h, int r) {
    for (int y = 0; y < h; y++) {
        int sum = 0;
        int count = 0;
        const uint8_t *row = src + (size_t)y * (size_t)w;
        uint8_t *drow = dst + (size_t)y * (size_t)w;
        for (int x = -r; x <= r; x++) {
            if (x >= 0 && x < w) { sum += row[x]; count++; }
        }
        for (int x = 0; x < w; x++) {
            drow[x] = (uint8_t)(count > 0 ? sum / count : 0);
            int out_x = x - r;
            int in_x = x + r + 1;
            if (out_x >= 0 && out_x < w) { sum -= row[out_x]; count--; }
            if (in_x >= 0 && in_x < w) { sum += row[in_x]; count++; }
        }
    }
}

static void box_blur_v(uint8_t *src, uint8_t *dst, int w, int h, int r) {
    for (int x = 0; x < w; x++) {
        int sum = 0;
        int count = 0;
        for (int y = -r; y <= r; y++) {
            if (y >= 0 && y < h) { sum += src[(size_t)y * (size_t)w + (size_t)x]; count++; }
        }
        for (int y = 0; y < h; y++) {
            dst[(size_t)y * (size_t)w + (size_t)x] = (uint8_t)(count > 0 ? sum / count : 0);
            int out_y = y - r;
            int in_y = y + r + 1;
            if (out_y >= 0 && out_y < h) { sum -= src[(size_t)out_y * (size_t)w + (size_t)x]; count--; }
            if (in_y >= 0 && in_y < h) { sum += src[(size_t)in_y * (size_t)w + (size_t)x]; count++; }
        }
    }
}

static uint8_t *blur_mask(const uint8_t *src, int w, int h, int radius) {
    if (radius < 1) return NULL;
    size_t n = (size_t)w * (size_t)h;
    uint8_t *a = (uint8_t *)malloc(n);
    uint8_t *b = (uint8_t *)malloc(n);
    if (!a || !b) { free(a); free(b); return NULL; }
    memcpy(a, src, n);
    /* Two box-blur passes approximate a gaussian. */
    for (int pass = 0; pass < 2; pass++) {
        box_blur_h(a, b, w, h, radius);
        box_blur_v(b, a, w, h, radius);
    }
    free(b);
    return a;
}

static inline double sample_mask(const uint8_t *m, int w, int h, double mx, double my) {
    double u = mx - 0.5;
    double v = my - 0.5;
    int x0 = (int)floor(u);
    int y0 = (int)floor(v);
    double fx = u - (double)x0;
    double fy = v - (double)y0;
    int x1 = x0 + 1;
    int y1 = y0 + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x0 >= w) x0 = w - 1;
    if (x1 >= w) x1 = w - 1;
    if (y0 >= h) y0 = h - 1;
    if (y1 >= h) y1 = h - 1;
    double a = m[(size_t)y0 * (size_t)w + (size_t)x0];
    double b = m[(size_t)y0 * (size_t)w + (size_t)x1];
    double c = m[(size_t)y1 * (size_t)w + (size_t)x0];
    double d = m[(size_t)y1 * (size_t)w + (size_t)x1];
    double top = a + (b - a) * fx;
    double bot = c + (d - c) * fx;
    return (top + (bot - top) * fy) / 255.0;
}

static inline CMColor lerp_color(CMColor a, CMColor b, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return cm_rgba((uint8_t)(a.r + (b.r - a.r) * t),
                   (uint8_t)(a.g + (b.g - a.g) * t),
                   (uint8_t)(a.b + (b.b - a.b) * t),
                   (uint8_t)(a.a + (b.a - a.a) * t));
}

void cm_text_draw(CMFramebuffer *fb, double cx, double cy, const char *text,
                  double px_size, const CMTextDrawOpts *opts) {
    if (!fb || !text || !*text || px_size < 1.0 || !opts) return;
    CMTextStyle style = opts->style;

    CMMask mask;
    memset(&mask, 0, sizeof(mask));
    CMFontFace *face = get_face(style);
    bool ok = false;
    if (face) ok = build_ttf_mask(face, text, px_size, &mask);
    if (!ok) ok = build_bitmap_mask(text, px_size, &mask);
    if (!ok || !mask.mask) return;

    uint8_t *blurred = NULL;
    int blur_r = 0;
    if (opts->has_glow && opts->glow_size > 0.5) {
        blur_r = (int)round(opts->glow_size * 0.5);
        if (blur_r < 1) blur_r = 1;
        blurred = blur_mask(mask.mask, mask.w, mask.h, blur_r);
    }

    double angle = opts->rotation_deg * (M_PI / 180.0);
    double ca = cos(angle);
    double sa = sin(angle);
    double half_w = (double)mask.w * 0.5;
    double half_h = (double)mask.h * 0.5;
    double ex = fabs(ca) * half_w + fabs(sa) * half_h + 2.0;
    double ey = fabs(sa) * half_w + fabs(ca) * half_h + 2.0;

    int x0 = (int)floor(cx - ex);
    int x1 = (int)ceil(cx + ex);
    int y0 = (int)floor(cy - ey);
    int y1 = (int)ceil(cy + ey);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fb->w) x1 = fb->w;
    if (y1 > fb->h) y1 = fb->h;

    double pad = (double)mask.pad;
    double span = (double)mask.w - pad * 2.0;
    if (span < 1.0) span = 1.0;

    for (int py = y0; py < y1; py++) {
        double dy = (double)py + 0.5 - cy;
        for (int px = x0; px < x1; px++) {
            double dx = (double)px + 0.5 - cx;
            double lx = dx * ca + dy * sa;
            double ly = -dx * sa + dy * ca;
            double mx = lx + half_w;
            double my = ly + half_h;
            if (mx < 0.0 || my < 0.0 || mx >= (double)mask.w || my >= (double)mask.h) continue;

            if (blurred) {
                double g = sample_mask(blurred, mask.w, mask.h, mx, my);
                double ga = g * 1.6 * opts->alpha;
                if (ga > 1.0) ga = 1.0;
                if (ga > 0.002) {
                    cm_fb_blend_pixel(fb, px, py, opts->glow_color, ga);
                }
            }

            double cov = sample_mask(mask.mask, mask.w, mask.h, mx, my);
            if (cov <= 0.002) continue;
            CMColor c = opts->color0;
            if (opts->gradient) {
                double t = (mx - pad) / span;
                c = lerp_color(opts->color0, opts->color1, t);
            }
            cm_fb_blend_pixel(fb, px, py, c, cov * opts->alpha);
        }
    }

    free(blurred);
    mask_free(&mask);
}
