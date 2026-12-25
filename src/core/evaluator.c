#include "core/evaluator.h"
#include "editor/font8x8.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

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

static void draw_text_scaled_f(CMFramebuffer *fb, double cx, double cy, const char *text,
                               CMColor c, double px_size, double alpha) {
    if (!text || !*text || px_size < 1.0) return;
    int len = (int)strlen(text);
    double cell = px_size / 8.0;
    double tw = (double)len * 8.0 * cell;
    double th = 8.0 * cell;
    int x0 = (int)floor(cx - tw * 0.5);
    int y0 = (int)floor(cy - th * 0.5);
    int x1 = (int)ceil(cx + tw * 0.5);
    int y1 = (int)ceil(cy + th * 0.5);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fb->w) x1 = fb->w;
    if (y1 > fb->h) y1 = fb->h;

    for (int py = y0; py < y1; py++) {
        double fy = ((double)py + 0.5 - (cy - th * 0.5)) / cell;
        int row = (int)floor(fy);
        if (row < 0 || row >= 8) continue;
        for (int px = x0; px < x1; px++) {
            double fx = ((double)px + 0.5 - (cx - tw * 0.5)) / cell;
            int gi = (int)floor(fx / 8.0);
            if (gi < 0 || gi >= len) continue;
            int col = (int)floor(fx - (double)gi * 8.0);
            if (col < 0 || col >= 8) continue;
            unsigned char ch = (unsigned char)text[gi];
            if (ch < 32 || ch > 126) ch = '?';
            if (CM_FONT8X8[ch - 32][row] & (0x80 >> col)) {
                cm_fb_blend_pixel(fb, px, py, c, alpha);
            }
        }
    }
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
        CMColor color  = cm_rgba(245, 245, 247, 255);
        CMColor grad_a = cm_rgba(239, 68, 68, 255);
        CMColor grad_b = cm_rgba(168, 85, 247, 255);
        bool is_grad   = false;

        for (size_t p = 0; p < ly->prop_count; p++) {
            const CMProp *pr = &ly->props[p];
            double ease_p = 1.0;
            if (pr->animated) {
                double dur = pr->dur > 0.0001 ? pr->dur : 0.5;
                ease_p = cm_ease_eval(pr->easing, local_t / dur);
            }

            if (strcmp(pr->key, "pos") == 0) {
                double ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
                eval_vec2(proj, pr->from, binds, bind_count, &ax, &ay);
                if (pr->animated && pr->to) {
                    eval_vec2(proj, pr->to, binds, bind_count, &bx, &by);
                    pos_x = ax + (bx - ax) * ease_p;
                    pos_y = ay + (by - ay) * ease_p;
                } else {
                    pos_x = ax;
                    pos_y = ay;
                }
            } else if (strcmp(pr->key, "opacity") == 0) {
                double a = eval_scalar(proj, pr->from, binds, bind_count, 1.0);
                if (pr->animated && pr->to) {
                    double b = eval_scalar(proj, pr->to, binds, bind_count, 1.0);
                    opacity = a + (b - a) * ease_p;
                } else {
                    opacity = a;
                }
            } else if (strcmp(pr->key, "scale_x") == 0) {
                double a = eval_scalar(proj, pr->from, binds, bind_count, 1.0);
                if (pr->animated && pr->to) {
                    double b = eval_scalar(proj, pr->to, binds, bind_count, 1.0);
                    scale_x = a + (b - a) * ease_p;
                } else {
                    scale_x = a;
                }
            } else if (strcmp(pr->key, "scale_y") == 0) {
                double a = eval_scalar(proj, pr->from, binds, bind_count, 1.0);
                if (pr->animated && pr->to) {
                    double b = eval_scalar(proj, pr->to, binds, bind_count, 1.0);
                    scale_y = a + (b - a) * ease_p;
                } else {
                    scale_y = a;
                }
            } else if (strcmp(pr->key, "size") == 0) {
                size_px = eval_scalar(proj, pr->from, binds, bind_count, 64.0);
            } else if (strcmp(pr->key, "color") == 0) {
                color = eval_color(proj, pr->from, binds, bind_count, color);
            } else if (strcmp(pr->key, "fill") == 0) {
                const CMExpr *r = resolve_expr(proj, pr->from, binds, bind_count);
                if (r && r->kind == EXPR_CALL && r->str &&
                    strcmp(r->str, "linear") == 0 && r->arg_count >= 2) {
                    is_grad = true;
                    grad_a = eval_color(proj, r->args[0].value, binds, bind_count, grad_a);
                    grad_b = eval_color(proj, r->args[1].value, binds, bind_count, grad_b);
                } else {
                    color = eval_color(proj, pr->from, binds, bind_count, color);
                    grad_a = grad_b = color;
                    is_grad = true;
                }
            }
        }

        double eff_alpha = global_alpha * opacity;
        if (eff_alpha <= 0.001) continue;

        double cx = (double)fb->w * 0.5 + pos_x * scale;
        double cy = (double)fb->h * 0.5 + pos_y * scale;

        if (strcmp(ly->kind, "Text") == 0) {
            const char *txt = "";
            if (ly->arg_count > 0) {
                const CMExpr *r = resolve_expr(proj, ly->args[0], binds, bind_count);
                if (r && r->kind == EXPR_STRING && r->str) txt = r->str;
            }
            /* Scale typography cleanly so it's readable at both TUI & HD sizes */
            double draw_px = size_px * scale * 1.15;
            if (draw_px < 7.0) draw_px = 7.0;
            draw_text_scaled_f(fb, cx, cy, txt, color, draw_px, eff_alpha);
        } else if (strcmp(ly->kind, "Rect") == 0) {
            double rw = ly->arg_count > 0 ? eval_scalar(proj, ly->args[0], binds, bind_count, 100.0) : 100.0;
            double rh = ly->arg_count > 1 ? eval_scalar(proj, ly->args[1], binds, bind_count, 20.0) : 20.0;
            double pw = rw * scale * scale_x;
            double ph = rh * scale * scale_y;
            if (ph < 1.5 && ph > 0.0) ph = 1.5;
            int rx = (int)floor(cx - pw * 0.5);
            int ry = (int)floor(cy - ph * 0.5);
            int iw = (int)ceil(pw);
            int ih = (int)ceil(ph);
            if (is_grad) {
                cm_fb_fill_rect_grad(fb, rx, ry, iw, ih, grad_a, grad_b, eff_alpha);
            } else {
                cm_fb_fill_rect_grad(fb, rx, ry, iw, ih, color, color, eff_alpha);
            }
        } else if (strcmp(ly->kind, "Circle") == 0) {
            double rad = ly->arg_count > 0 ? eval_scalar(proj, ly->args[0], binds, bind_count, 50.0) : 50.0;
            int pr = (int)round(rad * scale * scale_x);
            cm_fb_fill_circle(fb, (int)round(cx), (int)round(cy), pr,
                              is_grad ? grad_a : color, eff_alpha);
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
        bg = cm_project_resolve_color(proj, proj->main_comp->background, bg);
    }
    cm_fb_clear(fb, bg);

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
