#ifndef CLAWMOTION_COMMON_H
#define CLAWMOTION_COMMON_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define CM_VERSION "0.1.0"
#define CM_MAX_PATH 1024

typedef struct {
    uint8_t r, g, b, a;
} CMColor;

static inline CMColor cm_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    CMColor c = { r, g, b, a };
    return c;
}

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
void sb_clear(StrBuf *sb);
void sb_reserve(StrBuf *sb, size_t extra);
void sb_append_len(StrBuf *sb, const char *s, size_t n);
void sb_append(StrBuf *sb, const char *s);
void sb_append_char(StrBuf *sb, char c);
void sb_appendf(StrBuf *sb, const char *fmt, ...);

char  *cm_strdup(const char *s);
char  *cm_strndup(const char *s, size_t n);
void   cm_strcopy(char *dst, size_t dst_sz, const char *src);
int    cm_strcasecmp(const char *a, const char *b);
bool   cm_ends_with(const char *s, const char *suffix);
bool   cm_parse_hex_color(const char *hex, CMColor *out);
double cm_now_ms(void);

typedef struct {
    char file[CM_MAX_PATH];
    int  line;
    int  col;
    bool is_error;
    char message[256];
} CMDiagnostic;

typedef struct {
    CMDiagnostic *items;
    size_t        count;
    size_t        cap;
} CMDiagList;

void diag_init(CMDiagList *list);
void diag_free(CMDiagList *list);
void diag_clear(CMDiagList *list);
void diag_add(CMDiagList *list, const char *file, int line, int col,
              bool is_error, const char *fmt, ...);
size_t diag_error_count(const CMDiagList *list);

/* File & path utilities */
char *cm_read_file(const char *path, size_t *out_len);
bool  cm_write_file(const char *path, const char *data, size_t len);
bool  cm_file_exists(const char *path);
bool  cm_is_dir(const char *path);
bool  cm_mkdir_p(const char *path);
bool  cm_remove_recursive(const char *path);
bool  cm_rename_path(const char *old_path, const char *new_path);

void cm_path_join(char *out, size_t out_sz, const char *a, const char *b);
void cm_path_dirname(char *out, size_t out_sz, const char *path);
const char *cm_path_basename(const char *path);
bool cm_abspath(const char *path, char *out, size_t out_sz);
void cm_relpath(const char *base, const char *target, char *out, size_t out_sz);

#endif
