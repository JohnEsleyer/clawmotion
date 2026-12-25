#include "core/image_out.h"

#include <stdio.h>
#include <stdlib.h>

bool cm_write_ppm(const char *path, const CMFramebuffer *fb) {
    if (!path || !fb || !fb->pixels) return false;
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    fprintf(fp, "P6\n%d %d\n255\n", fb->w, fb->h);
    size_t n = (size_t)fb->w * (size_t)fb->h;
    uint8_t *rgb = (uint8_t *)malloc(n * 3);
    if (!rgb) {
        fclose(fp);
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        rgb[i * 3 + 0] = fb->pixels[i * 4 + 0];
        rgb[i * 3 + 1] = fb->pixels[i * 4 + 1];
        rgb[i * 3 + 2] = fb->pixels[i * 4 + 2];
    }
    bool ok = fwrite(rgb, 1, n * 3, fp) == n * 3;
    free(rgb);
    if (fclose(fp) != 0) ok = false;
    return ok;
}

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

bool cm_write_bmp(const char *path, const CMFramebuffer *fb) {
    if (!path || !fb || !fb->pixels) return false;
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;

    int row_stride = (fb->w * 3 + 3) & ~3;
    uint32_t data_size = (uint32_t)row_stride * (uint32_t)fb->h;
    uint32_t file_size = 54 + data_size;

    uint8_t hdr[54] = {0};
    hdr[0] = 'B';
    hdr[1] = 'M';
    put_le32(hdr + 2, file_size);
    put_le32(hdr + 10, 54);
    put_le32(hdr + 14, 40);
    put_le32(hdr + 18, (uint32_t)fb->w);
    put_le32(hdr + 22, (uint32_t)fb->h);
    put_le16(hdr + 26, 1);
    put_le16(hdr + 28, 24);
    put_le32(hdr + 34, data_size);

    bool ok = fwrite(hdr, 1, 54, fp) == 54;
    uint8_t *row = (uint8_t *)calloc((size_t)row_stride, 1);
    if (!row) {
        fclose(fp);
        return false;
    }
    for (int y = fb->h - 1; y >= 0 && ok; y--) {
        for (int x = 0; x < fb->w; x++) {
            size_t idx = ((size_t)y * (size_t)fb->w + (size_t)x) * 4;
            row[x * 3 + 0] = fb->pixels[idx + 2]; /* B */
            row[x * 3 + 1] = fb->pixels[idx + 1]; /* G */
            row[x * 3 + 2] = fb->pixels[idx + 0]; /* R */
        }
        if (fwrite(row, 1, (size_t)row_stride, fp) != (size_t)row_stride) ok = false;
    }
    free(row);
    if (fclose(fp) != 0) ok = false;
    return ok;
}
