#include "core/evaluator.h"
#include "core/text_render.h"
#include "editor/font8x8.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

CMFramebuffer *cm_fb_create(int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    CMFramebuffer *fb = (CMFramebuffer *)malloc(sizeof(CMFramebuffer));
    fb->w      = w;
    fb->h      = h;
    fb->pixels = (uint8_t *)calloc((size_t)w * (size_t)h * 4, 1);
    return fb;
}

void cm_fb_free(CMFramebuffer *fb) {
    if (!fb) return;
    free(fb->pixels);
    free(fb);
}

void cm_fb_clear(CMFramebuffer *fb, CMColor c) {
    if (!fb || !fb->pixels) return;
    size_t n = (size_t)fb->w * (size_t)fb->h;
    for (size_t i = 0; i < n; i++) {
        fb->pixels[i * 4 + 0] = c.r;
        fb->pixels[i * 4 + 1] = c.g;
        fb->pixels[i * 4 + 2] = c.b;
        fb->pixels[i * 4 + 3] = c.a;
    }
}

void cm_fb_blend_pixel(CMFramebuffer *fb, int x, int y, CMColor c, double alpha) {
    if (!fb || x < 0 || y < 0 || x >= fb->w || y >= fb->h) return;
    double a = alpha * ((double)c.a / 255.0);
    if (a <= 0.0) return;
    if (a > 1.0) a = 1.0;
    size_t idx = ((size_t)y * (size_t)fb->w + (size_t)x) * 4;
    double inv = 1.0 - a;
    fb->pixels[idx + 0] = (uint8_t)((double)c.r * a + (double)fb->pixels[idx + 0] * inv);
    fb->pixels[idx + 1] = (uint8_t)((double)c.g * a + (double)fb->pixels[idx + 1] * inv);
    fb->pixels[idx + 2] = (uint8_t)((double)c.b * a + (double)fb->pixels[idx + 2] * inv);
    fb->pixels[idx + 3] = 255;
}

void cm_fb_fill_rect(CMFramebuffer *fb, int x, int y, int w, int h, CMColor c) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > fb->w) ? fb->w : x + w;
    int y1 = (y + h > fb->h) ? fb->h : y + h;
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            cm_fb_blend_pixel(fb, px, py, c, 1.0);
        }
    }
}

void cm_fb_fill_rect_grad(CMFramebuffer *fb, int x, int y, int w, int h,
                          CMColor c0, CMColor c1, double alpha) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > fb->w) ? fb->w : x + w;
    int y1 = (y + h > fb->h) ? fb->h : y + h;
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            double t = (w > 1) ? (double)(px - x) / (double)(w - 1) : 0.0;
            if (t < 0.0) t = 0.0;
            if (t > 1.0) t = 1.0;
            CMColor c = cm_rgba(
                (uint8_t)(c0.r + (c1.r - c0.r) * t),
                (uint8_t)(c0.g + (c1.g - c0.g) * t),
                (uint8_t)(c0.b + (c1.b - c0.b) * t),
                255
            );
            cm_fb_blend_pixel(fb, px, py, c, alpha);
        }
    }
}

void cm_fb_draw_rect_outline(CMFramebuffer *fb, int x, int y, int w, int h, CMColor c) {
    cm_fb_fill_rect(fb, x, y, w, 1, c);
    cm_fb_fill_rect(fb, x, y + h - 1, w, 1, c);
    cm_fb_fill_rect(fb, x, y, 1, h, c);
    cm_fb_fill_rect(fb, x + w - 1, y, 1, h, c);
}

void cm_fb_fill_circle(CMFramebuffer *fb, int cx, int cy, int r, CMColor c, double alpha) {
    if (r <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) {
                cm_fb_blend_pixel(fb, cx + dx, cy + dy, c, alpha);
            }
        }
    }
}

void cm_fb_draw_text(CMFramebuffer *fb, int x, int y, const char *text,
                     CMColor c, int scale, double alpha) {
    if (!text || scale <= 0) return;
    int cx = x;
    for (const char *p = text; *p; p++) {
        unsigned char ch = (unsigned char)*p;
        if (ch == '\n') {
            cx = x;
            y += 9 * scale;
            continue;
        }
        if (ch < 32 || ch > 126) ch = '?';
        const uint8_t *glyph = CM_FONT8X8[ch - 32];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; col++) {
                if (bits & (0x80 >> col)) {
                    for (int sy = 0; sy < scale; sy++) {
                        for (int sx = 0; sx < scale; sx++) {
                            cm_fb_blend_pixel(fb, cx + col * scale + sx,
                                              y + row * scale + sy, c, alpha);
                        }
                    }
                }
            }
        }
        cx += 8 * scale;
    }
}

void cm_fb_draw_text_centered(CMFramebuffer *fb, int cx, int cy, const char *text,
                              CMColor c, int scale, double alpha) {
    if (!text || scale <= 0) return;
    int len = (int)strlen(text);
    int tw  = len * 8 * scale;
    int th  = 8 * scale;
    cm_fb_draw_text(fb, cx - tw / 2, cy - th / 2, text, c, scale, alpha);
}

double cm_ease_eval(const char *name, double t) {
    if (t <= 0.0) return 0.0;
    if (t >= 1.0) return 1.0;
    if (!name || strcmp(name, "linear") == 0) return t;
    if (strcmp(name, "ease_out") == 0 || strcmp(name, "cubic") == 0) {
        double inv = 1.0 - t;
        return 1.0 - inv * inv * inv;
    }
    if (strcmp(name, "ease_in") == 0) {
        return t * t * t;
    }
    if (strcmp(name, "ease_in_out") == 0) {
        return t < 0.5 ? 4.0 * t * t * t : 1.0 - pow(-2.0 * t + 2.0, 3.0) / 2.0;
    }
    return 1.0 - pow(1.0 - t, 3.0);
}

double cm_project_duration(const CMProject *proj) {
    if (!proj || !proj->main_comp) return 6.0;
    if (proj->main_comp->has_duration && proj->main_comp->duration > 0.0) {
        return proj->main_comp->duration;
    }
    double max_end = 0.0;
    for (size_t i = 0; i < proj->main_comp->track_count; i++) {
        const CMTrack *tr = &proj->main_comp->tracks[i];
        for (size_t j = 0; j < tr->clip_count; j++) {
            if (tr->clips[j].end > max_end) max_end = tr->clips[j].end;
        }
    }
    return max_end > 0.0 ? max_end : 6.0;
}

typedef struct {
    const char *name;
    CMExpr     *val;
} CMBinding;

static const CMExpr *resolve_expr(const CMProject *proj, const CMExpr *e,
                                  const CMBinding *binds, size_t bind_count) {
    if (!e) return NULL;
    if (e->kind == EXPR_IDENT && e->str) {
        for (size_t i = 0; i < bind_count; i++) {
            if (binds[i].name && strcmp(binds[i].name, e->str) == 0 && binds[i].val) {
                return resolve_expr(proj, binds[i].val, NULL, 0);
            }
        }
        const CMConstDecl *c = cm_project_find_const(proj, e->str);
        if (c && c->value) return c->value;
    }
    return e;
}

static double eval_scalar(const CMProject *proj, const CMExpr *e,
                          const CMBinding *binds, size_t bind_count, double fallback) {
    const CMExpr *r = resolve_expr(proj, e, binds, bind_count);
    if (!r) return fallback;
    if (r->kind == EXPR_NUMBER || r->kind == EXPR_PX || r->kind == EXPR_TIME) return r->num;
    if (r->kind == EXPR_PERCENT) return r->num / 100.0;
    return fallback;
}

static CMColor eval_color(const CMProject *proj, const CMExpr *e,
                          const CMBinding *binds, size_t bind_count, CMColor fallback) {
    const CMExpr *r = resolve_expr(proj, e, binds, bind_count);
    if (!r) return fallback;
    if (r->kind == EXPR_COLOR) return r->color;
    return fallback;
}

static void eval_vec2(const CMProject *proj, const CMExpr *e,
                      const CMBinding *binds, size_t bind_count,
                      double *ox, double *oy) {
    const CMExpr *r = resolve_expr(proj, e, binds, bind_count);
    if (r && r->kind == EXPR_VEC2) {
        *ox = eval_scalar(proj, r->x, binds, bind_count, 0.0);
        *oy = eval_scalar(proj, r->y, binds, bind_count, 0.0);
    }
}

static inline CMColor lerp_color(CMColor a, CMColor b, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return cm_rgba((uint8_t)(a.r + (b.r - a.r) * t),
                   (uint8_t)(a.g + (b.g - a.g) * t),
                   (uint8_t)(a.b + (b.b - a.b) * t),
                   (uint8_t)(a.a + (b.a - a.a) * t));
}

static int resolve_font_style(const CMProject *proj, const CMExpr *font_expr,
                              const CMBinding *binds, size_t bind_count) {
    const CMExpr *r = resolve_expr(proj, font_expr, binds, bind_count);
    if (!r || r->kind != EXPR_CALL || !r->str || strcmp(r->str, "font") != 0) {
        return CM_TEXT_REGULAR;
    }
    const char *name = NULL;
    double weight = -1.0;
    for (size_t i = 0; i < r->arg_count; i++) {
        CMCallArg *a = &r->args[i];
        if (a->name && strcmp(a->name, "weight") == 0) {
            weight = eval_scalar(proj, a->value, binds, bind_count, 400.0);
        } else if (!a->name && !name) {
            const CMExpr *v = resolve_expr(proj, a->value, binds, bind_count);
            if (v && v->kind == EXPR_STRING) name = v->str;
        }
    }
    if (name && (strstr(name, "Mono") || strstr(name, "mono") ||
                 strstr(name, "Code") || strstr(name, "code"))) {
        return CM_TEXT_MONO;
    }
    if (weight < 0.0) {
        weight = (name && (strstr(name, "Bold") || strstr(name, "bold"))) ? 700.0 : 400.0;
    }
    return weight >= 600.0 ? CM_TEXT_BOLD : CM_TEXT_REGULAR;
}

static double eval_scalar_anim(const CMProject *proj, const CMProp *pr, double t,
                               const CMBinding *binds, size_t bind_count,
                               double fallback) {
    double a = eval_scalar(proj, pr->from, binds, bind_count, fallback);
    if (!pr->animated) return a;
    if (pr->key_count > 0) {
        double cur = a;
        double local = t;
        for (size_t i = 0; i < pr->key_count; i++) {
            const CMKey *k = &pr->keys[i];
            double dur = k->dur > 0.0001 ? k->dur : 0.5;
            double next = eval_scalar(proj, k->to, binds, bind_count, cur);
            if (local <= dur) {
                double e = cm_ease_eval(k->easing, local / dur);
                return cur + (next - cur) * e;
            }
            local -= dur;
            cur = next;
        }
        return cur;
    }
    double b = pr->to ? eval_scalar(proj, pr->to, binds, bind_count, a) : a;
    double dur = pr->dur > 0.0001 ? pr->dur : 0.5;
    double e = cm_ease_eval(pr->easing, t / dur);
    return a + (b - a) * e;
}

static void eval_vec2_anim(const CMProject *proj, const CMProp *pr, double t,
                           const CMBinding *binds, size_t bind_count,
                           double *ox, double *oy) {
    double ax = 0.0, ay = 0.0;
    eval_vec2(proj, pr->from, binds, bind_count, &ax, &ay);
    if (!pr->animated) {
        *ox = ax;
        *oy = ay;
        return;
    }
    if (pr->key_count > 0) {
        double cur_x = ax, cur_y = ay;
        double local = t;
        for (size_t i = 0; i < pr->key_count; i++) {
            const CMKey *k = &pr->keys[i];
            double dur = k->dur > 0.0001 ? k->dur : 0.5;
            double nx = cur_x, ny = cur_y;
            eval_vec2(proj, k->to, binds, bind_count, &nx, &ny);
            if (local <= dur) {
                double e = cm_ease_eval(k->easing, local / dur);
                *ox = cur_x + (nx - cur_x) * e;
                *oy = cur_y + (ny - cur_y) * e;
                return;
            }
            local -= dur;
            cur_x = nx;
            cur_y = ny;
        }
        *ox = cur_x;
        *oy = cur_y;
        return;
    }
    double bx = ax, by = ay;
    if (pr->to) eval_vec2(proj, pr->to, binds, bind_count, &bx, &by);
    double dur = pr->dur > 0.0001 ? pr->dur : 0.5;
    double e = cm_ease_eval(pr->easing, t / dur);
    *ox = ax + (bx - ax) * e;
    *oy = ay + (by - ay) * e;
}

static void fill_background_gradient(CMFramebuffer *fb, CMColor c0, CMColor c1,
                                     double angle_deg) {
    double a = angle_deg * (M_PI / 180.0);
    double dir_x = cos(a), dir_y = sin(a);
    double hw = (double)fb->w * 0.5;
    double hh = (double)fb->h * 0.5;
    double extent = fabs(hw * dir_x) + fabs(hh * dir_y);
    if (extent < 1e-6) extent = 1.0;
    for (int y = 0; y < fb->h; y++) {
        double dy = (double)y + 0.5 - hh;
        for (int x = 0; x < fb->w; x++) {
            double dx = (double)x + 0.5 - hw;
            double t = 0.5 + (dx * dir_x + dy * dir_y) / (2.0 * extent);
            CMColor c = lerp_color(c0, c1, t);
            cm_fb_blend_pixel(fb, x, y, c, 1.0);
        }
    }
}

typedef enum {
    SHAPE_RECT = 0,
    SHAPE_CIRCLE,
    SHAPE_RING,
    SHAPE_BURST
} CMShapeKind;

static void draw_shape_sdf(CMFramebuffer *fb, CMShapeKind kind,
                           double cx, double cy,
                           double scale_x, double scale_y, double rotation_deg,
                           double p1, double p2, double p3,
                           CMColor c0, CMColor c1, bool gradient, bool radial,
                           double grad_angle_deg, double alpha,
                           bool has_glow, CMColor glow_color, double glow_size) {
    if (alpha <= 0.0005) return;
    if (fabs(scale_x) < 1e-4 || fabs(scale_y) < 1e-4) return;

    double hx = 0.0, hy = 0.0;
    if (kind == SHAPE_RECT) {
        hx = p1 * 0.5;
        hy = p2 * 0.5;
    } else if (kind == SHAPE_CIRCLE) {
        hx = hy = p1;
    } else if (kind == SHAPE_RING) {
        hx = hy = p1 + p2 * 0.5;
    } else { /* SHAPE_BURST */
        hx = hy = p1;
    }
    if (hx <= 0.0 || hy <= 0.0) return;

    double rot = rotation_deg * (M_PI / 180.0);
    double ca = cos(rot), sa = sin(rot);
    double ex = fabs(ca) * hx * fabs(scale_x) + fabs(sa) * hy * fabs(scale_y);
    double ey = fabs(sa) * hx * fabs(scale_x) + fabs(ca) * hy * fabs(scale_y);
    double pad = has_glow ? glow_size * 2.5 + 2.0 : 2.0;
    int bx0 = (int)floor(cx - ex - pad);
    int bx1 = (int)ceil(cx + ex + pad);
    int by0 = (int)floor(cy - ey - pad);
    int by1 = (int)ceil(cy + ey + pad);
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 > fb->w) bx1 = fb->w;
    if (by1 > fb->h) by1 = fb->h;

    double avg_scale = (fabs(scale_x) + fabs(scale_y)) * 0.5;
    double ga = grad_angle_deg * (M_PI / 180.0);
    double gdx = cos(ga), gdy = sin(ga);
    double grad_extent = 1.0;
    if (kind == SHAPE_RECT) {
        grad_extent = hx * fabs(gdx) + hy * fabs(gdy);
    } else {
        grad_extent = hx;
    }
    if (grad_extent < 1e-6) grad_extent = 1.0;
    double glow_sigma = glow_size > 0.5 ? glow_size * 0.45 : 1.0;

    for (int py = by0; py < by1; py++) {
        double dy = (double)py + 0.5 - cy;
        for (int px = bx0; px < bx1; px++) {
            double dx = (double)px + 0.5 - cx;
            double lx = dx * ca + dy * sa;
            double ly = -dx * sa + dy * ca;
            double u = lx / scale_x;
            double v = ly / scale_y;
            double sdf = 0.0;
            if (kind == SHAPE_RECT) {
                double r = p3;
                double max_r = hx < hy ? hx : hy;
                if (r > max_r) r = max_r;
                if (r < 0.0) r = 0.0;
                double qx = fabs(u) - (hx - r);
                double qy = fabs(v) - (hy - r);
                double ox = qx > 0.0 ? qx : 0.0;
                double oy = qy > 0.0 ? qy : 0.0;
                double inside = qx > qy ? qx : qy;
                if (inside > 0.0) inside = 0.0;
                sdf = sqrt(ox * ox + oy * oy) + inside - r;
            } else if (kind == SHAPE_CIRCLE) {
                sdf = sqrt(u * u + v * v) - p1;
            } else if (kind == SHAPE_RING) {
                sdf = fabs(sqrt(u * u + v * v) - p1) - p2 * 0.5;
            } else {
                double radius = p1;
                double rays = p2;
                if (rays < 1.0) rays = 1.0;
                double width = p3;
                double len = sqrt(u * u + v * v);
                double a = len > 1e-6 ? atan2(v, u) : 0.0;
                double sector = 2.0 * M_PI / rays;
                double fold = a - sector * round(a / sector);
                double rx = len * cos(fold);
                double ry = len * sin(fold);
                double qx = -rx;
                double qx2 = rx - radius;
                if (qx2 > qx) qx = qx2;
                double qy = fabs(ry) - width * 0.5;
                double ox = qx > 0.0 ? qx : 0.0;
                double oy = qy > 0.0 ? qy : 0.0;
                double inside = qx > qy ? qx : qy;
                if (inside > 0.0) inside = 0.0;
                sdf = sqrt(ox * ox + oy * oy) + inside;
            }
            double dist = sdf * avg_scale;
            double cov = 0.5 - dist;
            if (cov < 0.0) cov = 0.0;
            if (cov > 1.0) cov = 1.0;

            if (has_glow && glow_size > 0.5 && cov < 0.999) {
                double d_out = dist > 0.0 ? dist : 0.0;
                double g = exp(-d_out / glow_sigma);
                double ga_alpha = g * 0.9 * alpha;
                if (ga_alpha > 0.002) {
                    cm_fb_blend_pixel(fb, px, py, glow_color, ga_alpha);
                }
            }
            if (cov <= 0.002) continue;
            CMColor c = c0;
            if (gradient) {
                double t;
                if (radial) {
                    if (kind == SHAPE_RECT) {
                        double nx = u / hx;
                        double ny = v / hy;
                        t = sqrt(nx * nx + ny * ny);
                    } else {
                        t = sqrt(u * u + v * v) / hx;
                    }
                } else {
                    t = 0.5 + (u * gdx + v * gdy) / (2.0 * grad_extent);
                }
                c = lerp_color(c0, c1, t);
            }
            cm_fb_blend_pixel(fb, px, py, c, cov * alpha);
        }
    }
}

static void render_comp(const CMProject *proj, const CMComp *comp,
                        double local_t, double global_alpha,
                        CMExpr **call_args, size_t call_arg_count,
                        CMFramebuffer *fb) {
    if (!comp || global_alpha <= 0.001) return;

    CMBinding binds[16];
    size_t bind_count = 0;
    for (size_t i = 0; i < comp->param_count && bind_count < 16; i++) {
        binds[bind_count].name = comp->params[i].name;
        binds[bind_count].val  = (i < call_arg_count) ? call_args[i] : NULL;
        bind_count++;
    }

    double out_w = (double)(proj->output.width > 0 ? proj->output.width : 1920);
    double out_h = (double)(proj->output.height > 0 ? proj->output.height : 1080);
    double sx = (double)fb->w / out_w;
    double sy = (double)fb->h / out_h;
    double scale = sx < sy ? sx : sy;

    /* Render layers declared inside this comp */
    for (size_t i = 0; i < comp->layer_count; i++) {
        const CMLayer *ly = &comp->layers[i];
        double pos_x = 0.0, pos_y = 0.0;
        double opacity = 1.0;
        double scale_x = 1.0;
        double scale_y = 1.0;
        double size_px = 64.0;
        double rotation = 0.0;
        double corner_radius = 0.0;
        double grad_angle = 0.0;
        double glow_size = 24.0;
        bool has_glow = false;
        CMColor glow_color = cm_rgba(168, 85, 247, 255);
        int font_style = CM_TEXT_REGULAR;
        CMColor color  = cm_rgba(245, 245, 247, 255);
        CMColor grad_a = cm_rgba(239, 68, 68, 255);
        CMColor grad_b = cm_rgba(168, 85, 247, 255);
        bool is_grad   = false;
        bool is_radial = false;

        for (size_t p = 0; p < ly->prop_count; p++) {
            const CMProp *pr = &ly->props[p];
            if (strcmp(pr->key, "pos") == 0) {
                eval_vec2_anim(proj, pr, local_t, binds, bind_count, &pos_x, &pos_y);
            } else if (strcmp(pr->key, "opacity") == 0) {
                opacity = eval_scalar_anim(proj, pr, local_t, binds, bind_count, 1.0);
            } else if (strcmp(pr->key, "scale_x") == 0) {
                scale_x = eval_scalar_anim(proj, pr, local_t, binds, bind_count, 1.0);
            } else if (strcmp(pr->key, "scale_y") == 0) {
                scale_y = eval_scalar_anim(proj, pr, local_t, binds, bind_count, 1.0);
            } else if (strcmp(pr->key, "rotation") == 0) {
                rotation = eval_scalar_anim(proj, pr, local_t, binds, bind_count, 0.0);
            } else if (strcmp(pr->key, "radius") == 0) {
                corner_radius = eval_scalar_anim(proj, pr, local_t, binds, bind_count, 0.0);
            } else if (strcmp(pr->key, "glow_size") == 0) {
                glow_size = eval_scalar_anim(proj, pr, local_t, binds, bind_count, 24.0);
            } else if (strcmp(pr->key, "glow") == 0) {
                glow_color = eval_color(proj, pr->from, binds, bind_count, glow_color);
                has_glow = true;
            } else if (strcmp(pr->key, "font") == 0) {
                font_style = resolve_font_style(proj, pr->from, binds, bind_count);
            } else if (strcmp(pr->key, "size") == 0) {
                size_px = eval_scalar_anim(proj, pr, local_t, binds, bind_count, 64.0);
            } else if (strcmp(pr->key, "color") == 0) {
                color = eval_color(proj, pr->from, binds, bind_count, color);
            } else if (strcmp(pr->key, "fill") == 0) {
                const CMExpr *r = resolve_expr(proj, pr->from, binds, bind_count);
                if (r && r->kind == EXPR_CALL && r->str &&
                    (strcmp(r->str, "linear") == 0 || strcmp(r->str, "radial") == 0) &&
                    r->arg_count >= 2) {
                    is_grad = true;
                    is_radial = (strcmp(r->str, "radial") == 0);
                    grad_a = eval_color(proj, r->args[0].value, binds, bind_count, grad_a);
                    grad_b = eval_color(proj, r->args[1].value, binds, bind_count, grad_b);
                    if (!is_radial && r->arg_count >= 3) {
                        grad_angle = eval_scalar(proj, r->args[2].value, binds, bind_count, 0.0);
                    } else {
                        grad_angle = 0.0;
                    }
                } else {
                    color = eval_color(proj, pr->from, binds, bind_count, color);
                    grad_a = grad_b = color;
                    is_grad = true;
                    is_radial = false;
                }
            }
        }

        double eff_alpha = global_alpha * opacity;
        if (eff_alpha <= 0.001) continue;

        double cx = (double)fb->w * 0.5 + pos_x * scale;
        double cy = (double)fb->h * 0.5 + pos_y * scale;
        CMColor fill_a = is_grad ? grad_a : color;
        CMColor fill_b = is_grad ? grad_b : color;
        double glow_px = glow_size * scale;

        if (strcmp(ly->kind, "Text") == 0) {
            const char *txt = "";
            if (ly->arg_count > 0) {
                const CMExpr *r = resolve_expr(proj, ly->args[0], binds, bind_count);
                if (r && r->kind == EXPR_STRING && r->str) txt = r->str;
            }
            double draw_px = size_px * scale * 1.15;
            if (draw_px < 7.0) draw_px = 7.0;
            CMTextDrawOpts opts;
            memset(&opts, 0, sizeof(opts));
            opts.style        = (CMTextStyle)font_style;
            opts.gradient     = is_grad;
            opts.color0       = fill_a;
            opts.color1       = fill_b;
            opts.alpha        = eff_alpha;
            opts.rotation_deg = rotation;
            opts.has_glow     = has_glow;
            opts.glow_color   = glow_color;
            opts.glow_size    = glow_px;
            cm_text_draw(fb, cx, cy, txt, draw_px, &opts);
        } else if (strcmp(ly->kind, "Rect") == 0) {
            double rw = ly->arg_count > 0 ? eval_scalar(proj, ly->args[0], binds, bind_count, 100.0) : 100.0;
            double rh = ly->arg_count > 1 ? eval_scalar(proj, ly->args[1], binds, bind_count, 20.0) : 20.0;
            draw_shape_sdf(fb, SHAPE_RECT, cx, cy, scale_x, scale_y, rotation,
                           rw * scale, rh * scale, corner_radius * scale,
                           fill_a, fill_b, is_grad, is_radial, grad_angle, eff_alpha,
                           has_glow, glow_color, glow_px);
        } else if (strcmp(ly->kind, "Circle") == 0) {
            double rad = ly->arg_count > 0 ? eval_scalar(proj, ly->args[0], binds, bind_count, 50.0) : 50.0;
            draw_shape_sdf(fb, SHAPE_CIRCLE, cx, cy, scale_x, scale_y, rotation,
                           rad * scale, 0.0, 0.0,
                           fill_a, fill_b, is_grad, is_radial, grad_angle, eff_alpha,
                           has_glow, glow_color, glow_px);
        } else if (strcmp(ly->kind, "Ring") == 0) {
            double rad = ly->arg_count > 0 ? eval_scalar(proj, ly->args[0], binds, bind_count, 50.0) : 50.0;
            double thick = ly->arg_count > 1 ? eval_scalar(proj, ly->args[1], binds, bind_count, 6.0) : 6.0;
            draw_shape_sdf(fb, SHAPE_RING, cx, cy, scale_x, scale_y, rotation,
                           rad * scale, thick * scale, 0.0,
                           fill_a, fill_b, is_grad, is_radial, grad_angle, eff_alpha,
                           has_glow, glow_color, glow_px);
        } else if (strcmp(ly->kind, "Burst") == 0) {
            double rad = ly->arg_count > 0 ? eval_scalar(proj, ly->args[0], binds, bind_count, 120.0) : 120.0;
            double rays = ly->arg_count > 1 ? eval_scalar(proj, ly->args[1], binds, bind_count, 12.0) : 12.0;
            double width = ly->arg_count > 2 ? eval_scalar(proj, ly->args[2], binds, bind_count, 6.0) : 6.0;
            draw_shape_sdf(fb, SHAPE_BURST, cx, cy, scale_x, scale_y, rotation,
                           rad * scale, rays, width * scale,
                           fill_a, fill_b, is_grad, is_radial, grad_angle, eff_alpha,
                           has_glow, glow_color, glow_px);
        }
    }

    /* Render nested tracks/clips */
    for (size_t t = 0; t < comp->track_count; t++) {
        const CMTrack *tr = &comp->tracks[t];
        for (size_t c = 0; c < tr->clip_count; c++) {
            const CMClip *cl = &tr->clips[c];
            if (local_t < cl->start || local_t > cl->end) continue;
            const CMComp *sub = cm_project_find_comp(proj, cl->comp_name);
            if (!sub) continue;

            double clip_alpha = global_alpha;
            if (cl->has_transition && cl->trans_dur > 0.0001) {
                double into = local_t - cl->start;
                if (into < cl->trans_dur) {
                    clip_alpha *= (into / cl->trans_dur);
                }
            }
            /* Also fade out slightly if another clip overlaps with a crossfade */
            for (size_t t2 = 0; t2 < comp->track_count; t2++) {
                if (t2 == t) continue;
                const CMTrack *tr2 = &comp->tracks[t2];
                for (size_t c2 = 0; c2 < tr2->clip_count; c2++) {
                    const CMClip *cl2 = &tr2->clips[c2];
                    if (cl2->has_transition && cl2->trans_dur > 0.0001 &&
                        local_t >= cl2->start && local_t <= cl2->start + cl2->trans_dur &&
                        cl2->start < cl->end && cl2->start > cl->start) {
                        double fade = 1.0 - (local_t - cl2->start) / cl2->trans_dur;
                        if (fade < 0.0) fade = 0.0;
                        clip_alpha *= fade;
                    }
                }
            }

            render_comp(proj, sub, local_t - cl->start, clip_alpha,
                        cl->args, cl->arg_count, fb);
        }
    }
}

void cm_eval_frame(const CMProject *proj, double t_sec, CMFramebuffer *fb) {
    if (!fb) return;
    CMColor bg = cm_rgba(3, 0, 5, 255);
    if (proj && proj->main_comp && proj->main_comp->background) {
        const CMExpr *be = resolve_expr(proj, proj->main_comp->background, NULL, 0);
        if (be && be->kind == EXPR_CALL && be->str &&
            strcmp(be->str, "linear") == 0 && be->arg_count >= 2) {
            CMColor c0 = eval_color(proj, be->args[0].value, NULL, 0, cm_rgba(3, 0, 5, 255));
            CMColor c1 = eval_color(proj, be->args[1].value, NULL, 0, cm_rgba(12, 4, 32, 255));
            double ang = be->arg_count >= 3
                       ? eval_scalar(proj, be->args[2].value, NULL, 0, 90.0)
                       : 90.0;
            fill_background_gradient(fb, c0, c1, ang);
        } else {
            bg = cm_project_resolve_color(proj, proj->main_comp->background, bg);
            cm_fb_clear(fb, bg);
        }
    } else {
        cm_fb_clear(fb, bg);
    }

    /* Subtle purple ambient radial glow matching ClawMotion proposal aesthetic */
    double cx = (double)fb->w * 0.5;
    double cy = (double)fb->h * 0.5;
    double max_r = (double)(fb->w > fb->h ? fb->w : fb->h) * 0.45;
    for (int y = 0; y < fb->h; y++) {
        double dy = (double)y - cy;
        for (int x = 0; x < fb->w; x++) {
            double dx = (double)x - cx;
            double d = sqrt(dx * dx + dy * dy) / max_r;
            if (d < 1.0) {
                double g = (1.0 - d) * (1.0 - d) * 0.14;
                cm_fb_blend_pixel(fb, x, y, cm_rgba(168, 85, 247, 255), g);
            }
        }
    }

    if (!proj || !proj->main_comp) {
        cm_fb_draw_text_centered(fb, fb->w / 2, fb->h / 2, "No Main() comp",
                                 cm_rgba(160, 160, 175, 255), 1, 1.0);
        return;
    }

    if (t_sec < 0.0) t_sec = 0.0;
    render_comp(proj, proj->main_comp, t_sec, 1.0, NULL, 0, fb);
}
