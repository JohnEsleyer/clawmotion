#ifndef CLAWMOTION_TEXT_RENDER_H
#define CLAWMOTION_TEXT_RENDER_H

#include "core/common.h"
#include "core/evaluator.h"

/* Font styles resolved from the `.cm` font(...) declaration. */
typedef enum {
    CM_TEXT_REGULAR = 0,
    CM_TEXT_BOLD    = 1,
    CM_TEXT_MONO    = 2
} CMTextStyle;

typedef struct {
    CMTextStyle style;
    bool        gradient;
    CMColor     color0;
    CMColor     color1;
    double      alpha;
    double      rotation_deg;
    bool        has_glow;
    CMColor     glow_color;
    double      glow_size;   /* blur radius in framebuffer pixels */
} CMTextDrawOpts;

/* Draw anti-aliased TrueType text centered at (cx, cy) with optional
 * gradient fill, rotation, and glow. Falls back to the built-in 8x8
 * bitmap font if no system font can be located. */
void cm_text_draw(CMFramebuffer *fb, double cx, double cy, const char *text,
                  double px_size, const CMTextDrawOpts *opts);

/* Exposed for tests/tools: number of loaded font faces. */
int  cm_text_loaded_fonts(void);

#endif
