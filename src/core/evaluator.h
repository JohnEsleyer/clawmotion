#ifndef CLAWMOTION_EVALUATOR_H
#define CLAWMOTION_EVALUATOR_H

#include "core/project.h"

typedef struct {
    int      w;
    int      h;
    uint8_t *pixels; /* RGBA, 4 bytes per pixel */
} CMFramebuffer;

CMFramebuffer *cm_fb_create(int w, int h);
void cm_fb_free(CMFramebuffer *fb);
void cm_fb_clear(CMFramebuffer *fb, CMColor c);
void cm_fb_blend_pixel(CMFramebuffer *fb, int x, int y, CMColor c, double alpha);
void cm_fb_fill_rect(CMFramebuffer *fb, int x, int y, int w, int h, CMColor c);
void cm_fb_fill_rect_grad(CMFramebuffer *fb, int x, int y, int w, int h,
                          CMColor c0, CMColor c1, double alpha);
void cm_fb_draw_rect_outline(CMFramebuffer *fb, int x, int y, int w, int h, CMColor c);
void cm_fb_fill_circle(CMFramebuffer *fb, int cx, int cy, int r, CMColor c, double alpha);
void cm_fb_draw_text(CMFramebuffer *fb, int x, int y, const char *text,
                     CMColor c, int scale, double alpha);
void cm_fb_draw_text_centered(CMFramebuffer *fb, int cx, int cy, const char *text,
                              CMColor c, int scale, double alpha);

double cm_ease_eval(const char *name, double t);
double cm_project_duration(const CMProject *proj);
void   cm_eval_frame(const CMProject *proj, double t_sec, CMFramebuffer *fb);

#endif
