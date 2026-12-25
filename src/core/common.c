#include "core/common.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len  = 0;
    sb->cap  = 0;
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len  = 0;
    sb->cap  = 0;
}

void sb_clear(StrBuf *sb) {
    sb->len = 0;
    if (sb->data) sb->data[0] = '\0';
}

void sb_reserve(StrBuf *sb, size_t extra) {
    size_t needed = sb->len + extra + 1;
    if (needed <= sb->cap) return;
    size_t new_cap = sb->cap ? sb->cap * 2 : 256;
    while (new_cap < needed) new_cap *= 2;
    char *p = (char *)realloc(sb->data, new_cap);
    if (!p) {
        fprintf(stderr, "clawmotion: out of memory\n");
        exit(1);
    }
    sb->data = p;
    sb->cap  = new_cap;
}

void sb_append_len(StrBuf *sb, const char *s, size_t n) {
    if (n == 0) return;
    sb_reserve(sb, n);
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void sb_append(StrBuf *sb, const char *s) {
    if (!s) return;
    sb_append_len(sb, s, strlen(s));
}

void sb_append_char(StrBuf *sb, char c) {
    sb_reserve(sb, 1);
    sb->data[sb->len++] = c;
    sb->data[sb->len]   = '\0';
}

void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        return;
    }
    sb_reserve(sb, (size_t)n);
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap2);
    sb->len += (size_t)n;
    va_end(ap2);
}

char *cm_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) {
        fprintf(stderr, "clawmotion: out of memory\n");
        exit(1);
    }
    memcpy(p, s, n + 1);
    return p;
}

char *cm_strndup(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) {
        fprintf(stderr, "clawmotion: out of memory\n");
        exit(1);
    }
    if (s && n > 0) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

void cm_strcopy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= dst_sz) n = dst_sz - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int cm_strcasecmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

bool cm_ends_with(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t sl = strlen(s);
    size_t pl = strlen(suffix);
    if (pl > sl) return false;
    return strcmp(s + sl - pl, suffix) == 0;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool cm_parse_hex_color(const char *hex, CMColor *out) {
    if (!hex || !out) return false;
    if (*hex == '#') hex++;
    size_t n = strlen(hex);
    if (n == 3 || n == 4) {
        int r = hex_val(hex[0]);
        int g = hex_val(hex[1]);
        int b = hex_val(hex[2]);
        int a = (n == 4) ? hex_val(hex[3]) : 15;
        if (r < 0 || g < 0 || b < 0 || a < 0) return false;
        *out = cm_rgba((uint8_t)(r * 17), (uint8_t)(g * 17),
                       (uint8_t)(b * 17), (uint8_t)(a * 17));
        return true;
    }
    if (n == 6 || n == 8) {
        int vals[8];
        for (size_t i = 0; i < n; i++) {
            vals[i] = hex_val(hex[i]);
            if (vals[i] < 0) return false;
        }
        uint8_t r = (uint8_t)(vals[0] * 16 + vals[1]);
        uint8_t g = (uint8_t)(vals[2] * 16 + vals[3]);
        uint8_t b = (uint8_t)(vals[4] * 16 + vals[5]);
        uint8_t a = (n == 8) ? (uint8_t)(vals[6] * 16 + vals[7]) : 255;
        *out = cm_rgba(r, g, b, a);
        return true;
    }
    return false;
}

double cm_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

void diag_init(CMDiagList *list) {
    list->items = NULL;
    list->count = 0;
    list->cap   = 0;
}

void diag_free(CMDiagList *list) {
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap   = 0;
}

void diag_clear(CMDiagList *list) {
    list->count = 0;
}

void diag_add(CMDiagList *list, const char *file, int line, int col,
              bool is_error, const char *fmt, ...) {
    if (list->count >= list->cap) {
        size_t new_cap = list->cap ? list->cap * 2 : 16;
        CMDiagnostic *p = (CMDiagnostic *)realloc(list->items, new_cap * sizeof(CMDiagnostic));
        if (!p) {
            fprintf(stderr, "clawmotion: out of memory\n");
            exit(1);
        }
        list->items = p;
        list->cap   = new_cap;
    }
    CMDiagnostic *d = &list->items[list->count++];
    cm_strcopy(d->file, sizeof(d->file), file ? file : "<input>");
    d->line     = line;
    d->col      = col;
    d->is_error = is_error;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(d->message, sizeof(d->message), fmt, ap);
    va_end(ap);
}

size_t diag_error_count(const CMDiagList *list) {
    size_t c = 0;
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i].is_error) c++;
    }
    return c;
}

char *cm_read_file(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    if (sz < 0) {
        fclose(fp);
        return NULL;
    }
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    size_t nread = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[nread] = '\0';
    if (out_len) *out_len = nread;
    return buf;
}

bool cm_write_file(const char *path, const char *data, size_t len) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    if (len > 0 && fwrite(data, 1, len, fp) != len) {
        fclose(fp);
        return false;
    }
    return fclose(fp) == 0;
}

bool cm_file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

bool cm_is_dir(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return false;
    return S_ISDIR(st.st_mode);
}

bool cm_mkdir_p(const char *path) {
    if (!path || !*path) return false;
    char tmp[CM_MAX_PATH];
    cm_strcopy(tmp, sizeof(tmp), path);
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = '\0';

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

bool cm_remove_recursive(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return false;
    if (!S_ISDIR(st.st_mode)) {
        return unlink(path) == 0;
    }
    DIR *dir = opendir(path);
    if (!dir) return false;
    struct dirent *ent;
    bool ok = true;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child[CM_MAX_PATH];
        cm_path_join(child, sizeof(child), path, ent->d_name);
        if (!cm_remove_recursive(child)) ok = false;
    }
    closedir(dir);
    if (rmdir(path) != 0) ok = false;
    return ok;
}

bool cm_rename_path(const char *old_path, const char *new_path) {
    return rename(old_path, new_path) == 0;
}

void cm_path_join(char *out, size_t out_sz, const char *a, const char *b) {
    if (!b || !*b) {
        cm_strcopy(out, out_sz, a);
        return;
    }
    if (b[0] == '/') {
        cm_strcopy(out, out_sz, b);
        return;
    }
    if (!a || !*a || strcmp(a, ".") == 0) {
        cm_strcopy(out, out_sz, b);
        return;
    }
    size_t al = strlen(a);
    while (al > 1 && a[al - 1] == '/') al--;
    if (al == 1 && a[0] == '/') {
        snprintf(out, out_sz, "/%s", b);
    } else {
        snprintf(out, out_sz, "%.*s/%s", (int)al, a, b);
    }
}

void cm_path_dirname(char *out, size_t out_sz, const char *path) {
    if (!path || !*path) {
        cm_strcopy(out, out_sz, ".");
        return;
    }
    cm_strcopy(out, out_sz, path);
    size_t len = strlen(out);
    while (len > 1 && out[len - 1] == '/') out[--len] = '\0';
    char *slash = strrchr(out, '/');
    if (!slash) {
        cm_strcopy(out, out_sz, ".");
    } else if (slash == out) {
        out[1] = '\0';
    } else {
        *slash = '\0';
    }
}

const char *cm_path_basename(const char *path) {
    if (!path) return "";
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

bool cm_abspath(const char *path, char *out, size_t out_sz) {
    /* realpath() may write up to PATH_MAX bytes; _FORTIFY_SOURCE requires a
     * buffer of at least PATH_MAX even when the resulting path is shorter. */
    char resolved[PATH_MAX];
    if (realpath(path, resolved) != NULL) {
        cm_strcopy(out, out_sz, resolved);
        return true;
    }
    if (path && path[0] == '/') {
        cm_strcopy(out, out_sz, path);
        return true;
    }
    char cwd[CM_MAX_PATH];
    if (!getcwd(cwd, sizeof(cwd))) return false;
    cm_path_join(out, out_sz, cwd, path ? path : ".");
    return true;
}

void cm_relpath(const char *base, const char *target, char *out, size_t out_sz) {
    size_t bl = strlen(base);
    if (strncmp(base, target, bl) == 0) {
        const char *rest = target + bl;
        if (*rest == '/') rest++;
        if (*rest == '\0') {
            cm_strcopy(out, out_sz, ".");
            return;
        }
        cm_strcopy(out, out_sz, rest);
        return;
    }
    cm_strcopy(out, out_sz, target);
}
