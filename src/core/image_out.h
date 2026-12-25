#ifndef CLAWMOTION_IMAGE_OUT_H
#define CLAWMOTION_IMAGE_OUT_H

#include "core/evaluator.h"

bool cm_write_ppm(const char *path, const CMFramebuffer *fb);
bool cm_write_bmp(const char *path, const CMFramebuffer *fb);

#endif
