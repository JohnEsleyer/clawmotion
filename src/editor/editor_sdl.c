#ifdef HAVE_SDL2

#include "clay.h"
#include "editor/clay_renderer_sdl.h"
#include "editor/editor_sdl.h"
#include "editor/editor_state.h"
#include "editor/font_render.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Palette ---- */
#define COL_BG         (Clay_Color){ 10, 10, 14, 255 }
#define COL_SURFACE    (Clay_Color){ 16, 15, 22, 255 }
#define COL_PANEL      (Clay_Color){ 13, 13, 18, 255 }
#define COL_ELEVATED   (Clay_Color){ 24, 22, 34, 255 }
#define COL_HOVER      (Clay_Color){ 34, 30, 46, 255 }
#define COL_ACTIVE     (Clay_Color){ 58, 28, 66, 255 }
#define COL_BORDER     (Clay_Color){ 40, 37, 54, 255 }
#define COL_ACCENT     (Clay_Color){ 239, 68, 68, 255 }
#define COL_VIOLET     (Clay_Color){ 168, 85, 247, 255 }
#define COL_TEXT       (Clay_Color){ 236, 236, 244, 255 }
#define COL_MUTED      (Clay_Color){ 148, 152, 170, 255 }
#define COL_DIM        (Clay_Color){ 96, 100, 118, 255 }
#define COL_GREEN      (Clay_Color){ 74, 222, 128, 255 }
#define COL_CLEAR      (Clay_Color){ 0, 0, 0, 0 }

static CMColor hl_color_cm(CMHighlightKind hk) {
    switch (hk) {
        case HL_KEYWORD:   return cm_rgba(196, 146, 255, 255);
        case HL_TYPE:      return cm_rgba(96, 165, 250, 255);
        case HL_STRING:    return cm_rgba(74, 222, 128, 255);
        case HL_NUMBER:    return cm_rgba(251, 146, 60, 255);
        case HL_COLOR_LIT: return cm_rgba(248, 113, 113, 255);
        case HL_COMMENT:   return cm_rgba(110, 116, 134, 255);
        case HL_PUNCT:     return cm_rgba(156, 163, 178, 255);
        default:           return cm_rgba(232, 234, 242, 255);
    }
}

static CMIconId file_icon(const CMFileNode *n) {
    if (n->is_dir) return n->is_expanded ? CM_ICON_FOLDER_OPEN : CM_ICON_FOLDER;
    switch (cm_ed_classify_file(n)) {
        case CM_FKIND_CM:    return CM_ICON_FILE_CM;
        case CM_FKIND_CODE:  return CM_ICON_FILE_CODE;
        case CM_FKIND_IMAGE: return CM_ICON_FILE_IMAGE;
        case CM_FKIND_MEDIA: return CM_ICON_FILE_MEDIA;
        default:             return CM_ICON_FILE_GENERIC;
    }
}

static CMColor file_icon_color(const CMFileNode *n) {
    if (n->is_dir) return cm_rgba(196, 181, 253, 255);
    switch (cm_ed_classify_file(n)) {
        case CM_FKIND_CM:    return cm_rgba(248, 113, 113, 255);
        case CM_FKIND_CODE:  return cm_rgba(96, 165, 250, 255);
        case CM_FKIND_IMAGE: return cm_rgba(52, 211, 153, 255);
        case CM_FKIND_MEDIA: return cm_rgba(251, 191, 36, 255);
        default:             return cm_rgba(148, 152, 170, 255);
    }
}

static bool pt_in_f(float px, float py, SDL_FRect r) {
    return px >= r.x && py >= r.y && px < r.x + r.w && py < r.y + r.h;
}

/* Per-frame arena for dynamic Clay strings & custom payloads */
#define FRAME_STR_CAP 32768
#define FRAME_PAY_CAP 512

typedef struct {
    CMEditorState      ed;
    CMFontSystem       fonts;
    CMClaySDLRenderer  clay_r;
    SDL_Renderer      *ren;

    /* Live viewport texture */
    SDL_Texture       *vp_tex;
    int                vp_tex_w;
    int                vp_tex_h;
    CMFramebuffer     *vp_fb;

    /* Last rendered interactive bounding boxes (logical coords) */
    SDL_FRect          code_rect;
    SDL_FRect          tl_rect;
    SDL_FRect          scrub_rect;
    SDL_FRect          vp_rect;

    /* Code editor metrics */
    float              code_font_px;
    float              code_line_h;
    float              code_char_w;
    float              code_gutter_w;
    int                code_vis_rows;
    int                code_vis_cols;

    /* Mouse interaction state */
    float              mouse_x;
    float              mouse_y;
    bool               mouse_down;
    bool               selecting_code;
    bool               scrubbing_bottom;
    bool               scrubbing_tl;
    double             last_click_ms;
    int                click_streak;
    int                last_click_row;
    int                last_click_col;
    int                last_tl_click_idx;
    double             last_tl_click_ms;

    /* Inline Explorer delete confirmation & inline file/folder editor */
    char               confirm_del_path[CM_MAX_PATH];
    int                inline_kind;       /* 0=none, 1=new file, 2=new folder, 3=rename */
    char               inline_target_dir[CM_MAX_PATH];
    char               inline_target_path[CM_MAX_PATH];
    char               inline_buf[256];
    int                inline_cursor;
    bool               inline_sel_all;
    float              inline_scroll_px;
    SDL_FRect          inline_rect;
    bool               inline_skip_row_click;

    /* Explorer double-click tracking (for inline rename) */
    int                last_tree_click_idx;
    double             last_tree_click_ms;

    /* Cursor blink */
    double             blink_reset_ms;

    /* Per-frame arenas */
    char               str_buf[FRAME_STR_CAP];
    size_t             str_used;
    CMCustomPayload    payloads[FRAME_PAY_CAP];
    size_t             pay_used;
} CMStudioApp;

enum {
    INLINE_NONE = 0,
    INLINE_NEW_FILE = 1,
    INLINE_NEW_FOLDER = 2,
    INLINE_RENAME = 3
};

static bool inline_has_non_ws(const char *s) {
    if (!s) return false;
    while (*s) {
        if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') return true;
        s++;
    }
    return false;
}

static void inline_reset(CMStudioApp *app) {
    app->inline_kind = INLINE_NONE;
    app->inline_target_dir[0] = '\0';
    app->inline_target_path[0] = '\0';
    app->inline_buf[0] = '\0';
    app->inline_cursor = 0;
    app->inline_sel_all = false;
    app->inline_scroll_px = 0.0f;
    app->inline_rect = (SDL_FRect){ 0, 0, 0, 0 };
}

static void inline_commit(CMStudioApp *app) {
    if (app->inline_kind == INLINE_NONE) return;
    int kind = app->inline_kind;
    char tdir[CM_MAX_PATH];
    char tpath[CM_MAX_PATH];
    char name[256];
    cm_strcopy(tdir, sizeof(tdir), app->inline_target_dir);
    cm_strcopy(tpath, sizeof(tpath), app->inline_target_path);
    cm_strcopy(name, sizeof(name), app->inline_buf);
    inline_reset(app);

    if (!inline_has_non_ws(name)) return;

    if (kind == INLINE_NEW_FILE) {
        if (cm_ed_create_file(&app->ed, tdir, name)) {
            app->ed.center_view = VIEW_CODE;
            app->ed.focus = FOCUS_EDITOR;
        }
    } else if (kind == INLINE_NEW_FOLDER) {
        cm_ed_create_folder(&app->ed, tdir, name);
        app->ed.focus = FOCUS_EXPLORER;
    } else if (kind == INLINE_RENAME) {
        cm_ed_rename_item(&app->ed, tpath, name);
        app->ed.focus = FOCUS_EXPLORER;
    }
}

static void inline_cancel(CMStudioApp *app) {
    inline_reset(app);
    app->ed.focus = FOCUS_EXPLORER;
}

static void begin_inline_new(CMStudioApp *app, int kind) {
    if (app->inline_kind != INLINE_NONE) inline_commit(app);
    app->confirm_del_path[0] = '\0';
    app->ed.show_explorer = true;
    app->ed.focus = FOCUS_EXPLORER;

    char tdir[CM_MAX_PATH];
    cm_strcopy(tdir, sizeof(tdir), cm_ftree_target_dir(&app->ed.tree, app->ed.tree_sel));
    cm_ftree_set_expanded(&app->ed.tree, tdir, true);

    app->inline_kind = kind;
    cm_strcopy(app->inline_target_dir, sizeof(app->inline_target_dir), tdir);
    app->inline_target_path[0] = '\0';
    app->inline_buf[0] = '\0';
    app->inline_cursor = 0;
    app->inline_sel_all = false;
    app->inline_scroll_px = 0.0f;
    app->blink_reset_ms = cm_now_ms();
}

static void begin_inline_rename(CMStudioApp *app, const CMFileNode *n) {
    if (!n || n->depth == 0) return;
    char path_copy[CM_MAX_PATH];
    char name_copy[256];
    cm_strcopy(path_copy, sizeof(path_copy), n->path);
    cm_strcopy(name_copy, sizeof(name_copy), n->name);

    if (app->inline_kind != INLINE_NONE) inline_commit(app);
    app->confirm_del_path[0] = '\0';
    app->ed.show_explorer = true;
    app->ed.focus = FOCUS_EXPLORER;

    app->inline_kind = INLINE_RENAME;
    app->inline_target_dir[0] = '\0';
    cm_strcopy(app->inline_target_path, sizeof(app->inline_target_path), path_copy);
    cm_strcopy(app->inline_buf, sizeof(app->inline_buf), name_copy);
    app->inline_cursor = (int)strlen(app->inline_buf);
    app->inline_sel_all = (app->inline_cursor > 0);
    app->inline_scroll_px = 0.0f;
    app->blink_reset_ms = cm_now_ms();
}

static void inline_insert_text(CMStudioApp *app, const char *text) {
    if (!text || !*text) return;
    if (app->inline_sel_all) {
        app->inline_buf[0] = '\0';
        app->inline_cursor = 0;
        app->inline_sel_all = false;
    }
    size_t len = strlen(app->inline_buf);
    for (const char *p = text; *p; p++) {
        unsigned char ch = (unsigned char)*p;
        if (ch < 32 || ch >= 127) continue;
        if (len + 1 >= sizeof(app->inline_buf)) break;
        memmove(app->inline_buf + app->inline_cursor + 1,
                app->inline_buf + app->inline_cursor,
                len - (size_t)app->inline_cursor + 1);
        app->inline_buf[app->inline_cursor++] = (char)ch;
        len++;
    }
    app->blink_reset_ms = cm_now_ms();
}

static void inline_backspace(CMStudioApp *app) {
    if (app->inline_sel_all) {
        app->inline_buf[0] = '\0';
        app->inline_cursor = 0;
        app->inline_sel_all = false;
    } else if (app->inline_cursor > 0) {
        size_t len = strlen(app->inline_buf);
        memmove(app->inline_buf + app->inline_cursor - 1,
                app->inline_buf + app->inline_cursor,
                len - (size_t)app->inline_cursor + 1);
        app->inline_cursor--;
    }
    app->blink_reset_ms = cm_now_ms();
}

static void inline_delete(CMStudioApp *app) {
    if (app->inline_sel_all) {
        app->inline_buf[0] = '\0';
        app->inline_cursor = 0;
        app->inline_sel_all = false;
    } else {
        size_t len = strlen(app->inline_buf);
        if ((size_t)app->inline_cursor < len) {
            memmove(app->inline_buf + app->inline_cursor,
                    app->inline_buf + app->inline_cursor + 1,
                    len - (size_t)app->inline_cursor);
        }
    }
    app->blink_reset_ms = cm_now_ms();
}

static int inline_pos_from_mouse(CMStudioApp *app, float mx) {
    float pad_x = 5.0f;
    float rel = (mx - (app->inline_rect.x + pad_x)) + app->inline_scroll_px;
    if (rel <= 0.0f) return 0;
    size_t len = strlen(app->inline_buf);
    float prev_w = 0.0f;
    for (size_t i = 1; i <= len; i++) {
        float w = cm_font_measure(&app->fonts, CM_FONT_UI, 12.0f, app->inline_buf, i);
        if (rel < (prev_w + w) * 0.5f) return (int)(i - 1);
        prev_w = w;
    }
    return (int)len;
}

static void format_aspect_ratio(int w, int h, char *out, size_t out_sz) {
    if (w <= 0 || h <= 0) {
        cm_strcopy(out, out_sz, "16:9");
        return;
    }
    int a = w, b = h;
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    int rw = w / a;
    int rh = h / a;
    if (rw > 32 || rh > 32) {
        snprintf(out, out_sz, "%.2f:1", (double)w / (double)h);
    } else {
        snprintf(out, out_sz, "%d:%d", rw, rh);
    }
}

static const char *truncate_ui_label(CMStudioApp *app, const char *text, float font_px, float max_w) {
    if (!text || max_w <= 12.0f) return "";
    size_t len = strlen(text);
    if (cm_font_measure(&app->fonts, CM_FONT_UI, font_px, text, len) <= max_w) {
        return text;
    }
    static char buf[280];
    if (len > 255) len = 255;
    while (len > 1) {
        len--;
        memcpy(buf, text, len);
        memcpy(buf + len, "...", 4);
        if (cm_font_measure(&app->fonts, CM_FONT_UI, font_px, buf, len + 3) <= max_w) {
            return buf;
        }
    }
    return "...";
}

static Clay_String frame_str(CMStudioApp *app, const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    if (app->str_used + n + 1 > FRAME_STR_CAP) {
        return CLAY_STRING("...");
    }
    char *dst = app->str_buf + app->str_used;
    memcpy(dst, s, n + 1);
    app->str_used += n + 1;
    Clay_String cs;
    cs.isStaticallyAllocated = false;
    cs.length = (int32_t)n;
    cs.chars  = dst;
    return cs;
}

static CMCustomPayload *frame_payload(CMStudioApp *app, CMCustomKind kind,
                                      CMIconId icon, CMColor col) {
    if (app->pay_used >= FRAME_PAY_CAP) return NULL;
    CMCustomPayload *p = &app->payloads[app->pay_used++];
    p->kind  = kind;
    p->icon  = icon;
    p->color = col;
    p->user  = NULL;
    return p;
}

static void handle_clay_error(Clay_ErrorData err) {
    fprintf(stderr, "clay error: %.*s\n", (int)err.errorText.length, err.errorText.chars);
}

/* ---- Code coordinate conversion ---- */
static void code_pos_from_mouse(const CMStudioApp *app, float mx, float my,
                                int *out_row, int *out_col) {
    const CMTab *t = NULL;
    if (app->ed.active_tab >= 0 && (size_t)app->ed.active_tab < app->ed.tab_count) {
        t = &app->ed.tabs[app->ed.active_tab];
    }
    if (!t || t->line_count == 0) {
        *out_row = 0;
        *out_col = 0;
        return;
    }
    float text_x0 = app->code_rect.x + app->code_gutter_w;
    float text_y0 = app->code_rect.y + 8.0f;
    int r = t->scroll_y + (int)floorf((my - text_y0) / app->code_line_h);
    if (r < 0) r = 0;
    if ((size_t)r >= t->line_count) r = (int)t->line_count - 1;

    float rel_x = mx - text_x0;
    int c = t->scroll_x + (int)floorf(rel_x / app->code_char_w + 0.45f);
    if (c < 0) c = 0;
    if ((size_t)c > t->lines[r].len) c = (int)t->lines[r].len;
    *out_row = r;
    *out_col = c;
}

/* ---- Custom Canvas Drawers ---- */
static void draw_code_canvas(CMClaySDLRenderer *r, SDL_FRect box, CMStudioApp *app) {
    app->code_rect = box;
    CMEditorState *ed = &app->ed;
    CMTab *t = cm_ed_active_tab(ed);

    cm_draw_rounded_rect(r, box.x, box.y, box.w, box.h, 8.0f, cm_rgba(12, 12, 17, 255));
    cm_draw_rounded_border(r, box.x, box.y, box.w, box.h, 8.0f, 1.0f, cm_rgba(38, 35, 50, 255));

    if (!t) {
        const char *msg = "Select a file in the explorer to start editing";
        float mw = cm_font_measure(r->fonts, CM_FONT_UI, 13.5f, msg, strlen(msg));
        cm_font_draw(r->fonts, CM_FONT_UI, 13.5f,
                     box.x + (box.w - mw) * 0.5f, box.y + box.h * 0.5f - 10.0f,
                     msg, strlen(msg), cm_rgba(120, 124, 142, 255));
        return;
    }

    float font_px = app->code_font_px;
    float line_h  = app->code_line_h;
    float char_w  = app->code_char_w;
    float gut_w   = app->code_gutter_w;
    float pad_top = 8.0f;

    app->code_vis_rows = (int)fmaxf(1.0f, floorf((box.h - pad_top * 2.0f) / line_h));
    app->code_vis_cols = (int)fmaxf(1.0f, floorf((box.w - gut_w - 14.0f) / char_w));

    /* Subtle gutter background */
    cm_draw_rounded_rect(r, box.x + 1, box.y + 1, gut_w - 10.0f, box.h - 2,
                         6.0f, cm_rgba(15, 14, 21, 255));

    int sr0 = 0, sc0 = 0, sr1 = 0, sc1 = 0;
    bool has_sel = cm_ed_get_selection(t, &sr0, &sc0, &sr1, &sc1);

    float dpi = r->dpi_scale;
    SDL_Rect clip = {
        (int)floorf((box.x + 2) * dpi), (int)floorf((box.y + 2) * dpi),
        (int)ceilf((box.w - 4) * dpi),  (int)ceilf((box.h - 4) * dpi)
    };
    SDL_RenderSetClipRect(r->ren, &clip);

    for (int vis = 0; vis <= app->code_vis_rows; vis++) {
        int li = t->scroll_y + vis;
        if (li < 0 || (size_t)li >= t->line_count) break;
        float ry = box.y + pad_top + (float)vis * line_h;
        const CMTextLine *ln = &t->lines[li];

        /* Active line highlight */
        if (li == t->cur_row && ed->focus == FOCUS_EDITOR && !has_sel) {
            cm_draw_rounded_rect(r, box.x + 4.0f, ry, box.w - 8.0f, line_h,
                                 3.0f, cm_rgba(32, 26, 44, 180));
        }

        /* Drag / Shift selection band */
        if (has_sel && li >= sr0 && li <= sr1) {
            int sel_a = (li == sr0) ? sc0 : 0;
            int sel_b = (li == sr1) ? sc1 : (int)ln->len + 1;
            int vis_a = sel_a - t->scroll_x;
            int vis_b = sel_b - t->scroll_x;
            if (vis_a < 0) vis_a = 0;
            if (vis_b > vis_a) {
                float sx = box.x + gut_w + (float)vis_a * char_w;
                float sw = (float)(vis_b - vis_a) * char_w;
                cm_draw_rounded_rect(r, sx, ry + 1.0f, sw, line_h - 2.0f,
                                     3.0f, cm_rgba(124, 58, 237, 115));
            }
        }

        /* Line number */
        char lnum[16];
        snprintf(lnum, sizeof(lnum), "%d", li + 1);
        float lw = cm_font_measure(r->fonts, CM_FONT_MONO, font_px - 1.0f, lnum, strlen(lnum));
        CMColor lcol = (li == t->cur_row && ed->focus == FOCUS_EDITOR)
            ? cm_rgba(248, 113, 113, 255)
            : cm_rgba(92, 96, 116, 255);
        cm_font_draw(r->fonts, CM_FONT_MONO, font_px - 1.0f,
                     box.x + gut_w - 18.0f - lw, ry + 1.0f,
                     lnum, strlen(lnum), lcol);

        /* Syntax-highlighted line rendered in runs for speed & crisp kerning */
        if (ln->len > 0) {
            CMHighlightKind *hl = (CMHighlightKind *)malloc((ln->len + 1) * sizeof(CMHighlightKind));
            cm_ed_tokenize_line(ln->data, ln->len, hl);
            size_t start_i = (size_t)(t->scroll_x < (int)ln->len ? t->scroll_x : (int)ln->len);
            size_t end_i   = start_i + (size_t)app->code_vis_cols + 4;
            if (end_i > ln->len) end_i = ln->len;

            size_t i = start_i;
            while (i < end_i) {
                CMHighlightKind hk = hl[i];
                size_t j = i + 1;
                while (j < end_i && hl[j] == hk) j++;
                float tx = box.x + gut_w + (float)((int)i - t->scroll_x) * char_w;
                cm_font_draw(r->fonts, CM_FONT_MONO, font_px,
                             tx, ry + 1.0f, ln->data + i, j - i, hl_color_cm(hk));
                i = j;
            }
            free(hl);
        }

        /* Smooth blinking caret */
        if (li == t->cur_row && ed->focus == FOCUS_EDITOR) {
            double blink = fmod(cm_now_ms() - app->blink_reset_ms, 1060.0);
            if (blink < 580.0) {
                float cx = box.x + gut_w + (float)(t->cur_col - t->scroll_x) * char_w;
                if (cx >= box.x + gut_w - 2.0f && cx < box.x + box.w - 4.0f) {
                    cm_draw_rounded_rect(r, cx, ry + 2.0f, 2.0f, line_h - 4.0f,
                                         1.0f, cm_rgba(248, 113, 113, 255));
                }
            }
        }
    }

    SDL_RenderSetClipRect(r->ren, NULL);
}

/* Multi-line Timeline constants */
#define TL_HDR_W   220.0f
#define TL_RULER_H  30.0f
#define TL_ROW_H    34.0f

static void draw_timeline_canvas(CMClaySDLRenderer *r, SDL_FRect box, CMStudioApp *app) {
    app->tl_rect = box;
    CMEditorState *ed = &app->ed;

    cm_draw_rounded_rect(r, box.x, box.y, box.w, box.h, 8.0f, cm_rgba(12, 12, 17, 255));
    cm_draw_rounded_border(r, box.x, box.y, box.w, box.h, 8.0f, 1.0f, cm_rgba(38, 35, 50, 255));

    float lane_x = box.x + TL_HDR_W;
    float lane_w = box.w - TL_HDR_W;
    if (lane_w < 40.0f) lane_w = 40.0f;
    float pps = (float)ed->tl_zoom;
    float scroll_x = (float)ed->tl_scroll_x;
    float scroll_y = (float)ed->tl_scroll_y;
    float cur_sec = (float)ed->frame / (float)(ed->fps > 0 ? ed->fps : 60);

    float dpi = r->dpi_scale;
    SDL_Rect outer_clip = {
        (int)floorf((box.x + 1) * dpi), (int)floorf((box.y + 1) * dpi),
        (int)ceilf((box.w - 2) * dpi),  (int)ceilf((box.h - 2) * dpi)
    };
    SDL_RenderSetClipRect(r->ren, &outer_clip);

    /* Ruler header */
    cm_draw_rounded_rect(r, box.x + 1, box.y + 1, box.w - 2, TL_RULER_H,
                         6.0f, cm_rgba(19, 18, 28, 255));
    cm_draw_line_aa(r, box.x, box.y + TL_RULER_H, box.x + box.w, box.y + TL_RULER_H,
                    1.0f, cm_rgba(44, 40, 58, 255));
    cm_draw_line_aa(r, lane_x, box.y, lane_x, box.y + box.h,
                    1.0f, cm_rgba(44, 40, 58, 255));

    const char *hdr_lbl = "ELEMENTS / SEQUENCE";
    cm_font_draw(r->fonts, CM_FONT_UI, 11.0f, box.x + 14.0f, box.y + 8.0f,
                 hdr_lbl, strlen(hdr_lbl), cm_rgba(128, 132, 150, 255));

    /* Time ruler ticks */
    SDL_Rect lane_clip = {
        (int)floorf(lane_x * dpi), (int)floorf((box.y + 1) * dpi),
        (int)ceilf((lane_w - 2) * dpi), (int)ceilf((box.h - 2) * dpi)
    };
    SDL_RenderSetClipRect(r->ren, &lane_clip);

    double step_major = (pps < 65.0f) ? 2.0 : (pps < 110.0f ? 1.0 : 0.5);
    double step_minor = step_major * 0.25;
    double max_t = fmax(ed->duration + 1.0, (double)(scroll_x + lane_w / pps) + 1.0);

    for (double t = 0.0; t <= max_t; t += step_minor) {
        float tx = lane_x + ((float)t - scroll_x) * pps;
        if (tx < lane_x - 20.0f || tx > box.x + box.w + 20.0f) continue;
        bool is_major = fabs(fmod(t + 1e-4, step_major)) < 1e-3;
        if (is_major) {
            cm_draw_line_aa(r, tx, box.y + TL_RULER_H - 12.0f, tx, box.y + TL_RULER_H,
                            1.0f, cm_rgba(108, 108, 132, 255));
            /* Subtle vertical gridline */
            cm_draw_line_aa(r, tx, box.y + TL_RULER_H, tx, box.y + box.h,
                            1.0f, cm_rgba(32, 30, 44, 170));
            char tbuf[32];
            snprintf(tbuf, sizeof(tbuf), "%.1fs", t);
            cm_font_draw(r->fonts, CM_FONT_MONO, 10.5f, tx + 4.0f, box.y + 5.0f,
                         tbuf, strlen(tbuf), cm_rgba(150, 154, 172, 255));
        } else {
            cm_draw_line_aa(r, tx, box.y + TL_RULER_H - 5.0f, tx, box.y + TL_RULER_H,
                            1.0f, cm_rgba(62, 60, 78, 255));
        }
    }

    /* Composition duration end marker */
    float end_x = lane_x + ((float)ed->duration - scroll_x) * pps;
    if (end_x >= lane_x && end_x <= box.x + box.w) {
        cm_draw_line_aa(r, end_x, box.y + TL_RULER_H, end_x, box.y + box.h,
                        1.5f, cm_rgba(168, 85, 247, 140));
    }

    /* Multi-line rows translated from AST */
    SDL_RenderSetClipRect(r->ren, &outer_clip);
    if (ed->tl_count == 0) {
        const char *empty = "Add tracks or layers in main.cm to populate the timeline";
        float ew = cm_font_measure(r->fonts, CM_FONT_UI, 13.0f, empty, strlen(empty));
        cm_font_draw(r->fonts, CM_FONT_UI, 13.0f,
                     lane_x + (lane_w - ew) * 0.5f, box.y + TL_RULER_H + 54.0f,
                     empty, strlen(empty), cm_rgba(118, 122, 140, 255));
    }

    int vis_row = 0;
    for (size_t i = 0; i < ed->tl_count; i++) {
        if (!cm_ed_tl_item_visible(ed, i)) continue;
        const CMTimelineItem *it = &ed->tl_items[i];
        float ry = box.y + TL_RULER_H + (float)vis_row * TL_ROW_H - scroll_y;
        vis_row++;
        if (ry + TL_ROW_H < box.y + TL_RULER_H || ry > box.y + box.h) continue;

        bool selected = ((int)i == ed->tl_selected);
        CMColor row_bg = selected
            ? cm_rgba(52, 28, 64, 210)
            : (vis_row % 2 == 0 ? cm_rgba(16, 15, 23, 255) : cm_rgba(13, 13, 19, 255));
        cm_draw_rounded_rect(r, box.x + 1, ry, box.w - 2, TL_ROW_H, 0.0f, row_bg);
        cm_draw_line_aa(r, box.x, ry + TL_ROW_H, box.x + box.w, ry + TL_ROW_H,
                        1.0f, cm_rgba(30, 28, 42, 255));

        /* Header cell (left column) */
        SDL_Rect hdr_clip = {
            (int)floorf((box.x + 2) * dpi), (int)floorf(fmaxf(ry, box.y + TL_RULER_H) * dpi),
            (int)ceilf((TL_HDR_W - 6) * dpi), (int)ceilf(TL_ROW_H * dpi)
        };
        SDL_RenderSetClipRect(r->ren, &hdr_clip);

        float indent = 10.0f + (float)it->depth * 14.0f;
        if (it->has_children) {
            bool col = cm_ed_tl_is_collapsed(ed, it->key);
            cm_draw_icon(r, col ? CM_ICON_CHEVRON_RIGHT : CM_ICON_CHEVRON_DOWN,
                         box.x + indent, ry + 11.0f, 12.0f, cm_rgba(150, 154, 174, 255));
        }

        CMIconId ic = (it->kind == TL_ITEM_TRACK) ? CM_ICON_TIMELINE
                    : (it->kind == TL_ITEM_CLIP)  ? CM_ICON_FILE_CM
                    : (it->kind == TL_ITEM_LAYER) ? CM_ICON_LAYERS
                    : CM_ICON_DIAMOND;
        cm_draw_icon(r, ic, box.x + indent + 15.0f, ry + 10.0f, 13.0f, it->color);

        float tx = box.x + indent + 33.0f;
        CMColor lbl_col = selected ? cm_rgba(255, 255, 255, 255)
                        : (it->kind == TL_ITEM_TRACK ? cm_rgba(232, 234, 244, 255)
                        : (it->kind == TL_ITEM_PROP  ? cm_rgba(216, 180, 254, 255)
                                                     : cm_rgba(206, 210, 224, 255)));
        cm_font_draw(r->fonts, CM_FONT_UI, it->kind == TL_ITEM_TRACK ? 12.5f : 12.0f,
                     tx, ry + 8.0f, it->label, strlen(it->label), lbl_col);

        /* Right-aligned compact detail tag in header */
        if (it->detail[0] && it->kind != TL_ITEM_CLIP) {
            float dw = cm_font_measure(r->fonts, CM_FONT_MONO, 10.0f, it->detail, strlen(it->detail));
            if (tx + cm_font_measure(r->fonts, CM_FONT_UI, 12.0f, it->label, strlen(it->label)) + dw + 14.0f
                < box.x + TL_HDR_W) {
                cm_font_draw(r->fonts, CM_FONT_MONO, 10.0f,
                             box.x + TL_HDR_W - dw - 10.0f, ry + 10.0f,
                             it->detail, strlen(it->detail), cm_rgba(120, 124, 144, 255));
            }
        }

        /* Lane bar (right scrollable area) */
        SDL_Rect bar_clip = {
            (int)floorf(lane_x * dpi), (int)floorf(fmaxf(ry, box.y + TL_RULER_H) * dpi),
            (int)ceilf((lane_w - 2) * dpi), (int)ceilf(TL_ROW_H * dpi)
        };
        SDL_RenderSetClipRect(r->ren, &bar_clip);

        float bx0 = lane_x + ((float)it->start_sec - scroll_x) * pps;
        float bx1 = lane_x + ((float)it->end_sec - scroll_x) * pps;
        float bw  = fmaxf(8.0f, bx1 - bx0);

        if (it->kind == TL_ITEM_TRACK) {
            cm_draw_rounded_rect(r, bx0, ry + 13.0f, bw, 8.0f, 4.0f,
                                 cm_rgba(it->color.r, it->color.g, it->color.b, 85));
            cm_draw_rounded_border(r, bx0, ry + 13.0f, bw, 8.0f, 4.0f, 1.0f,
                                   cm_rgba(it->color.r, it->color.g, it->color.b, 165));
        } else if (it->kind == TL_ITEM_CLIP) {
            cm_draw_rounded_rect_grad(r, bx0, ry + 5.0f, bw, TL_ROW_H - 10.0f, 6.0f,
                                      cm_rgba(it->color.r, it->color.g, it->color.b, 215),
                                      cm_rgba(it->color2.r, it->color2.g, it->color2.b, 215));
            if (it->has_trans && it->trans_dur > 0.01) {
                float tw = fminf(bw, (float)it->trans_dur * pps);
                cm_draw_rounded_rect(r, bx0, ry + 5.0f, tw, TL_ROW_H - 10.0f, 6.0f,
                                     cm_rgba(255, 255, 255, 58));
                cm_draw_line_aa(r, bx0, ry + TL_ROW_H - 5.0f, bx0 + tw, ry + 5.0f,
                                1.5f, cm_rgba(255, 255, 255, 190));
            }
            cm_draw_rounded_border(r, bx0, ry + 5.0f, bw, TL_ROW_H - 10.0f, 6.0f,
                                   selected ? 1.5f : 1.0f,
                                   selected ? cm_rgba(255, 255, 255, 230) : cm_rgba(255, 255, 255, 70));
            char clbl[180];
            if (it->detail[0]) snprintf(clbl, sizeof(clbl), "%s %s", it->label, it->detail);
            else snprintf(clbl, sizeof(clbl), "%s", it->label);
            cm_font_draw(r->fonts, CM_FONT_UI, 11.5f, bx0 + 8.0f, ry + 8.5f,
                         clbl, strlen(clbl), cm_rgba(255, 255, 255, 250));
        } else if (it->kind == TL_ITEM_LAYER) {
            cm_draw_rounded_rect(r, bx0, ry + 9.0f, bw, TL_ROW_H - 18.0f, 4.0f,
                                 cm_rgba(it->color.r, it->color.g, it->color.b, 90));
            cm_draw_rounded_border(r, bx0, ry + 9.0f, bw, TL_ROW_H - 18.0f, 4.0f, 1.0f,
                                   cm_rgba(it->color.r, it->color.g, it->color.b, 210));
        } else { /* TL_ITEM_PROP animation curve */
            float cy_mid = ry + TL_ROW_H * 0.5f;
            cm_draw_rounded_rect(r, bx0, ry + 11.0f, bw, 12.0f, 4.0f,
                                 cm_rgba(251, 146, 60, 70));
            /* Eased ramp curve inside bar */
            int segs = 12;
            float prev_x = bx0, prev_y = ry + 22.0f;
            for (int s = 1; s <= segs; s++) {
                float u = (float)s / (float)segs;
                float ev = (float)cm_ease_eval(it->easing, (double)u);
                float nx = bx0 + bw * u;
                float ny = ry + 22.0f - ev * 10.0f;
                cm_draw_line_aa(r, prev_x, prev_y, nx, ny, 1.5f,
                                cm_rgba(253, 186, 116, 230));
                prev_x = nx;
                prev_y = ny;
            }
            /* Keyframe diamonds at start & end */
            cm_draw_icon(r, CM_ICON_DIAMOND, bx0 - 5.0f, cy_mid - 5.0f, 10.0f,
                         cm_rgba(254, 215, 170, 255));
            cm_draw_icon(r, CM_ICON_DIAMOND, bx0 + bw - 5.0f, cy_mid - 5.0f, 10.0f,
                         cm_rgba(248, 113, 113, 255));
        }

        /* Header divider overlay */
        SDL_RenderSetClipRect(r->ren, &outer_clip);
        cm_draw_line_aa(r, lane_x, ry, lane_x, ry + TL_ROW_H, 1.0f, cm_rgba(44, 40, 58, 255));
    }

    /* Continuous vertical playhead */
    SDL_RenderSetClipRect(r->ren, &lane_clip);
    float ph_x = lane_x + (cur_sec - scroll_x) * pps;
    if (ph_x >= lane_x && ph_x <= box.x + box.w) {
        cm_draw_line_aa(r, ph_x, box.y + TL_RULER_H, ph_x, box.y + box.h,
                        1.8f, cm_rgba(239, 68, 68, 255));
        cm_draw_rounded_rect(r, ph_x - 22.0f, box.y + 4.0f, 44.0f, 18.0f,
                             4.0f, cm_rgba(239, 68, 68, 255));
        char pbuf[16];
        snprintf(pbuf, sizeof(pbuf), "%.2fs", cur_sec);
        float pw = cm_font_measure(r->fonts, CM_FONT_MONO, 10.0f, pbuf, strlen(pbuf));
        cm_font_draw(r->fonts, CM_FONT_MONO, 10.0f,
                     ph_x - pw * 0.5f, box.y + 6.5f,
                     pbuf, strlen(pbuf), cm_rgba(255, 255, 255, 255));
    }

    SDL_RenderSetClipRect(r->ren, NULL);
}

static void draw_viewport_canvas(CMClaySDLRenderer *r, SDL_FRect box, CMStudioApp *app) {
    app->vp_rect = box;
    if (box.w < 20.0f || box.h < 20.0f) return;

    /* Subtle dark stage frame so non-16:9 ratios sit cleanly centered */
    cm_draw_rounded_rect(r, box.x, box.y, box.w, box.h, 8.0f, cm_rgba(7, 7, 11, 255));
    cm_draw_rounded_border(r, box.x, box.y, box.w, box.h, 8.0f, 1.0f, cm_rgba(32, 29, 44, 255));

    float pad = 8.0f;
    float avail_w = fmaxf(16.0f, box.w - pad * 2.0f);
    float avail_h = fmaxf(16.0f, box.h - pad * 2.0f);

    int out_w = (app->ed.project && app->ed.project->output.width > 0)
        ? app->ed.project->output.width : 1920;
    int out_h = (app->ed.project && app->ed.project->output.height > 0)
        ? app->ed.project->output.height : 1080;
    float aspect = (float)out_w / (float)out_h;
    if (aspect < 0.1f) aspect = 0.1f;
    if (aspect > 10.0f) aspect = 10.0f;

    float vw = avail_w;
    float vh = vw / aspect;
    if (vh > avail_h) {
        vh = avail_h;
        vw = vh * aspect;
    }
    float vx = box.x + (box.w - vw) * 0.5f;
    float vy = box.y + (box.h - vh) * 0.5f;

    /* Scale render buffer proportionally to preserve exact project aspect ratio */
    float target_pw = vw * r->dpi_scale;
    float target_ph = vh * r->dpi_scale;
    const float max_dim = 960.0f;
    if (target_pw > max_dim || target_ph > max_dim) {
        float s = max_dim / fmaxf(target_pw, target_ph);
        target_pw *= s;
        target_ph *= s;
    }
    int pw = (int)roundf(target_pw);
    int ph = (int)roundf(target_ph);
    if (pw < 16) pw = 16;
    if (ph < 16) ph = 16;

    if (!app->vp_fb || app->vp_tex_w != pw || app->vp_tex_h != ph) {
        cm_fb_free(app->vp_fb);
        if (app->vp_tex) SDL_DestroyTexture(app->vp_tex);
        app->vp_fb = cm_fb_create(pw, ph);
        app->vp_tex = SDL_CreateTexture(r->ren, SDL_PIXELFORMAT_ABGR8888,
                                        SDL_TEXTUREACCESS_STREAMING, pw, ph);
        app->vp_tex_w = pw;
        app->vp_tex_h = ph;
    }

    double sec = (double)app->ed.frame / (double)(app->ed.fps > 0 ? app->ed.fps : 60);
    if (app->ed.project && app->vp_fb) {
        cm_eval_frame(app->ed.project, sec, app->vp_fb);
        SDL_UpdateTexture(app->vp_tex, NULL, app->vp_fb->pixels, pw * 4);
    }

    if (app->vp_tex) {
        float dpi = r->dpi_scale;
        SDL_FRect dst = { vx * dpi, vy * dpi, vw * dpi, vh * dpi };
        SDL_RenderCopyF(r->ren, app->vp_tex, NULL, &dst);
    }
    cm_draw_rounded_border(r, vx - 1.0f, vy - 1.0f, vw + 2.0f, vh + 2.0f,
                           4.0f, 1.0f, cm_rgba(72, 62, 96, 255));
}

static void draw_scrub_canvas(CMClaySDLRenderer *r, SDL_FRect box, CMStudioApp *app) {
    app->scrub_rect = box;
    CMEditorState *ed = &app->ed;
    float track_y = box.y + (box.h - 6.0f) * 0.5f;
    cm_draw_rounded_rect(r, box.x, track_y, box.w, 6.0f, 3.0f, cm_rgba(38, 35, 52, 255));

    /* Draw subtle clip span markers from Main() tracks */
    if (ed->duration > 0.01) {
        for (size_t i = 0; i < ed->tl_count; i++) {
            const CMTimelineItem *it = &ed->tl_items[i];
            if (it->kind != TL_ITEM_CLIP) continue;
            float f0 = (float)(it->start_sec / ed->duration);
            float f1 = (float)(it->end_sec / ed->duration);
            if (f0 < 0.0f) f0 = 0.0f;
            if (f1 > 1.0f) f1 = 1.0f;
            cm_draw_rounded_rect(r, box.x + f0 * box.w, track_y - 6.0f,
                                 fmaxf(3.0f, (f1 - f0) * box.w), 3.0f, 1.5f,
                                 cm_rgba(it->color.r, it->color.g, it->color.b, 145));
        }
    }

    float frac = (ed->total_frames > 0) ? (float)ed->frame / (float)ed->total_frames : 0.0f;
    float fill_w = frac * box.w;
    if (fill_w > 2.0f) {
        cm_draw_rounded_rect_grad(r, box.x, track_y, fill_w, 6.0f, 3.0f,
                                  cm_rgba(239, 68, 68, 255), cm_rgba(168, 85, 247, 255));
    }
    cm_draw_circle(r, box.x + fill_w, box.y + box.h * 0.5f, 7.0f, cm_rgba(255, 255, 255, 255));
    cm_draw_circle(r, box.x + fill_w, box.y + box.h * 0.5f, 3.5f, cm_rgba(239, 68, 68, 255));
}

static void draw_inline_input(CMClaySDLRenderer *r, SDL_FRect box, CMStudioApp *app) {
    app->inline_rect = box;
    cm_draw_rounded_rect(r, box.x, box.y, box.w, box.h, 4.0f, cm_rgba(18, 16, 26, 255));
    cm_draw_rounded_border(r, box.x, box.y, box.w, box.h, 4.0f, 1.0f, cm_rgba(168, 85, 247, 255));

    float pad_x = 5.0f;
    float inner_w = fmaxf(4.0f, box.w - pad_x * 2.0f);
    size_t len = strlen(app->inline_buf);
    float caret_x_full = cm_font_measure(r->fonts, CM_FONT_UI, 12.0f,
                                         app->inline_buf, (size_t)app->inline_cursor);

    if (caret_x_full - app->inline_scroll_px > inner_w - 2.0f) {
        app->inline_scroll_px = caret_x_full - inner_w + 2.0f;
    }
    if (caret_x_full - app->inline_scroll_px < 0.0f) {
        app->inline_scroll_px = caret_x_full;
    }
    if (app->inline_scroll_px < 0.0f) app->inline_scroll_px = 0.0f;

    float dpi = r->dpi_scale;
    SDL_Rect prev_clip;
    bool had_clip = SDL_RenderIsClipEnabled(r->ren);
    if (had_clip) SDL_RenderGetClipRect(r->ren, &prev_clip);

    SDL_Rect sub = {
        (int)floorf((box.x + 2.0f) * dpi),
        (int)floorf((box.y + 1.0f) * dpi),
        (int)ceilf(fmaxf(0.0f, box.w - 4.0f) * dpi),
        (int)ceilf(fmaxf(0.0f, box.h - 2.0f) * dpi)
    };
    if (had_clip) {
        SDL_Rect inter;
        if (!SDL_IntersectRect(&prev_clip, &sub, &inter)) {
            inter.x = prev_clip.x;
            inter.y = prev_clip.y;
            inter.w = 0;
            inter.h = 0;
        }
        sub = inter;
    }
    SDL_RenderSetClipRect(r->ren, &sub);

    float tx = box.x + pad_x - app->inline_scroll_px;
    float lh = cm_font_line_height(r->fonts, CM_FONT_UI, 12.0f);
    float ty = box.y + (box.h - lh) * 0.5f;

    if (len == 0) {
        const char *ph = (app->inline_kind == INLINE_NEW_FOLDER) ? "Folder name..."
                       : (app->inline_kind == INLINE_NEW_FILE)   ? "File name..."
                                                                 : "Name...";
        cm_font_draw(r->fonts, CM_FONT_UI, 12.0f, box.x + pad_x, ty,
                     ph, strlen(ph), cm_rgba(110, 114, 134, 255));
    } else {
        if (app->inline_sel_all) {
            float tw = cm_font_measure(r->fonts, CM_FONT_UI, 12.0f, app->inline_buf, len);
            cm_draw_rounded_rect(r, tx - 1.0f, box.y + 3.0f, tw + 2.0f, box.h - 6.0f,
                                 2.0f, cm_rgba(124, 58, 237, 150));
        }
        cm_font_draw(r->fonts, CM_FONT_UI, 12.0f, tx, ty,
                     app->inline_buf, len, cm_rgba(244, 244, 252, 255));
    }

    double blink = fmod(cm_now_ms() - app->blink_reset_ms, 1000.0);
    if (blink < 560.0) {
        float cx = tx + caret_x_full;
        cm_draw_rounded_rect(r, cx, box.y + 3.0f, 1.5f, box.h - 6.0f,
                             0.5f, cm_rgba(248, 113, 113, 255));
    }

    if (had_clip) SDL_RenderSetClipRect(r->ren, &prev_clip);
    else SDL_RenderSetClipRect(r->ren, NULL);
}

static void custom_draw_cb(CMClaySDLRenderer *r, SDL_FRect box,
                           const CMCustomPayload *p, void *ctx) {
    CMStudioApp *app = (CMStudioApp *)ctx;
    switch (p->kind) {
        case CM_CUSTOM_CODE_VIEW:     draw_code_canvas(r, box, app); break;
        case CM_CUSTOM_TIMELINE_VIEW: draw_timeline_canvas(r, box, app); break;
        case CM_CUSTOM_VIEWPORT:      draw_viewport_canvas(r, box, app); break;
        case CM_CUSTOM_SCRUB_BAR:     draw_scrub_canvas(r, box, app); break;
        case CM_CUSTOM_INLINE_INPUT:  draw_inline_input(r, box, app); break;
        default: break;
    }
}

/* ---- Clay UI Helper Builders ---- */
static void icon_el(CMStudioApp *app, CMIconId id, float sz, CMColor col) {
    CMCustomPayload *p = frame_payload(app, CM_CUSTOM_ICON, id, col);
    CLAY_AUTO_ID({
        .layout = { .sizing = { .width = CLAY_SIZING_FIXED(sz), .height = CLAY_SIZING_FIXED(sz) } },
        .custom = { .customData = p }
    }) {}
}

/* ---- Hover / Click Action Registry ---- */
typedef enum {
    ACT_NONE = 0,
    ACT_NEW_FILE,
    ACT_NEW_FOLDER,
    ACT_REFRESH,
    ACT_TOGGLE_HIDDEN,
    ACT_TOGGLE_EXPLORER,
    ACT_TOGGLE_PREVIEW,
    ACT_VIEW_CODE,
    ACT_VIEW_TIMELINE,
    ACT_PLAY_PAUSE,
    ACT_STEP_BACK,
    ACT_STEP_FWD,
    ACT_ZOOM_OUT,
    ACT_ZOOM_IN,
    ACT_JUMP_SELECTED_TL,
    ACT_TREE_ROW,
    ACT_ROW_DELETE,
    ACT_ROW_DELETE_YES,
    ACT_ROW_DELETE_NO,
    ACT_OPEN_TAB,
    ACT_CLOSE_TAB
} CMUIActionKind;

typedef struct {
    CMUIActionKind kind;
    int            index;
} CMUIAction;

#define MAX_ACTIONS 4096
static CMUIAction g_actions[MAX_ACTIONS];
static int g_action_count = 0;
static CMStudioApp *g_app = NULL;
static bool g_left_clicked = false;
static const CMUIAction *g_pending_action = NULL;

static CMUIAction *reg_act(CMUIActionKind k, int idx) {
    if (g_action_count >= MAX_ACTIONS) return NULL;
    CMUIAction *a = &g_actions[g_action_count++];
    a->kind  = k;
    a->index = idx;
    return a;
}

static void on_ui_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    (void)elementId;
    (void)pointerData;
    if (!g_left_clicked || !g_app || !userData) return;
    /* Clay traverses parent -> child in pre-order, so overwriting keeps the
     * innermost hit element (e.g. TabClose wins over FileTab). */
    g_pending_action = (const CMUIAction *)userData;
}

static void dispatch_ui_action(CMStudioApp *app, const CMUIAction *act) {
    CMEditorState *ed = &app->ed;

    if (act->kind != ACT_ROW_DELETE &&
        act->kind != ACT_ROW_DELETE_YES &&
        act->kind != ACT_ROW_DELETE_NO) {
        app->confirm_del_path[0] = '\0';
    }

    switch (act->kind) {
        case ACT_NEW_FILE:        begin_inline_new(app, INLINE_NEW_FILE); break;
        case ACT_NEW_FOLDER:      begin_inline_new(app, INLINE_NEW_FOLDER); break;
        case ACT_REFRESH:
            cm_ftree_refresh(&ed->tree);
            cm_ed_recompile(ed);
            snprintf(ed->status_msg, sizeof(ed->status_msg), "Refreshed project");
            break;
        case ACT_TOGGLE_HIDDEN:
            ed->tree.show_hidden = !ed->tree.show_hidden;
            cm_ftree_refresh(&ed->tree);
            break;
        case ACT_TOGGLE_EXPLORER: ed->show_explorer = !ed->show_explorer; break;
        case ACT_TOGGLE_PREVIEW:  ed->show_preview = !ed->show_preview; break;
        case ACT_VIEW_CODE:
            ed->center_view = VIEW_CODE;
            ed->focus = FOCUS_EDITOR;
            break;
        case ACT_VIEW_TIMELINE:
            ed->center_view = VIEW_TIMELINE;
            ed->focus = FOCUS_TIMELINE;
            cm_ed_rebuild_timeline(ed);
            break;
        case ACT_PLAY_PAUSE:
            ed->playing = !ed->playing;
            ed->last_play_ms = cm_now_ms();
            break;
        case ACT_STEP_BACK: cm_ed_step_frame(ed, -1); break;
        case ACT_STEP_FWD:  cm_ed_step_frame(ed, 1); break;
        case ACT_ZOOM_OUT:  ed->tl_zoom = fmax(40.0, ed->tl_zoom * 0.8); break;
        case ACT_ZOOM_IN:   ed->tl_zoom = fmin(420.0, ed->tl_zoom * 1.25); break;
        case ACT_JUMP_SELECTED_TL:
            if (ed->tl_selected >= 0 && (size_t)ed->tl_selected < ed->tl_count) {
                const CMTimelineItem *it = &ed->tl_items[ed->tl_selected];
                cm_ed_jump_to(ed, it->file, it->line);
            }
            break;
        case ACT_TREE_ROW: {
            CMFileNode *n = cm_ftree_get(&ed->tree, (size_t)act->index);
            if (n) {
                double now = cm_now_ms();
                bool is_dbl = (app->last_tree_click_idx == act->index &&
                               (now - app->last_tree_click_ms) < 400.0);
                app->last_tree_click_idx = act->index;
                app->last_tree_click_ms  = is_dbl ? 0.0 : now;

                ed->tree_sel = (size_t)act->index;
                if (is_dbl && n->depth > 0) {
                    if (n->is_dir) cm_ftree_toggle_expand(&ed->tree, n);
                    begin_inline_rename(app, n);
                } else if (n->is_dir) {
                    cm_ftree_toggle_expand(&ed->tree, n);
                    ed->focus = FOCUS_EXPLORER;
                } else {
                    cm_ed_open_file(ed, n->path);
                    ed->center_view = VIEW_CODE;
                    ed->focus = FOCUS_EDITOR;
                }
            }
            break;
        }
        case ACT_ROW_DELETE: {
            CMFileNode *n = cm_ftree_get(&ed->tree, (size_t)act->index);
            if (n && n->depth > 0) {
                ed->tree_sel = (size_t)act->index;
                ed->focus = FOCUS_EXPLORER;
                cm_strcopy(app->confirm_del_path, sizeof(app->confirm_del_path), n->path);
            }
            break;
        }
        case ACT_ROW_DELETE_YES: {
            if (app->confirm_del_path[0]) {
                cm_ed_delete_item(ed, app->confirm_del_path);
                app->confirm_del_path[0] = '\0';
            }
            break;
        }
        case ACT_ROW_DELETE_NO: {
            app->confirm_del_path[0] = '\0';
            break;
        }
        case ACT_OPEN_TAB:
            if (act->index >= 0 && (size_t)act->index < ed->tab_count) {
                ed->active_tab = act->index;
                ed->center_view = VIEW_CODE;
                ed->focus = FOCUS_EDITOR;
            }
            break;
        case ACT_CLOSE_TAB:
            cm_ed_close_tab(ed, act->index);
            break;
        default:
            break;
    }
}

static void build_layout(CMStudioApp *app, int win_w, int win_h) {
    app->str_used = 0;
    app->pay_used = 0;
    g_action_count = 0;
    CMEditorState *ed = &app->ed;

    size_t err_cnt = ed->project ? diag_error_count(&ed->project->diags) : 0;
    double cur_sec = (double)ed->frame / (double)(ed->fps > 0 ? ed->fps : 60);

    Clay_BeginLayout();

    CLAY(CLAY_ID("Root"), {
        .layout = {
            .sizing = { .width = CLAY_SIZING_FIXED((float)win_w), .height = CLAY_SIZING_FIXED((float)win_h) },
            .layoutDirection = CLAY_TOP_TO_BOTTOM
        },
        .backgroundColor = COL_BG
    }) {
        /* ======== TOP CHROME BAR ======== */
        CLAY(CLAY_ID("TopBar"), {
            .layout = {
                .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(42) },
                .padding = { 14, 14, 0, 0 },
                .childGap = 12,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = COL_SURFACE,
            .border = { .width = { .bottom = 1 }, .color = COL_BORDER }
        }) {
            /* Brand mark + project title */
            icon_el(app, CM_ICON_FILE_CM, 18.0f, cm_rgba(239, 68, 68, 255));
            CLAY_TEXT(CLAY_STRING("ClawMotion"), CLAY_TEXT_CONFIG({
                .fontId = CM_FONT_UI, .fontSize = 14, .textColor = COL_TEXT
            }));
            char proj_buf[160];
            snprintf(proj_buf, sizeof(proj_buf), "/  %s", cm_path_basename(ed->root_dir));
            CLAY_TEXT(frame_str(app, proj_buf), CLAY_TEXT_CONFIG({
                .fontId = CM_FONT_UI, .fontSize = 13, .textColor = COL_MUTED
            }));

            CLAY_AUTO_ID({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

            /* Panel toggles */
            CLAY(CLAY_ID("BtnToggleExp"), {
                .layout = {
                    .padding = { 8, 8, 5, 5 }, .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                },
                .cornerRadius = CLAY_CORNER_RADIUS(6),
                .backgroundColor = Clay_Hovered() ? COL_HOVER : (ed->show_explorer ? COL_ELEVATED : COL_CLEAR)
            }) {
                Clay_OnHover(on_ui_hover, reg_act(ACT_TOGGLE_EXPLORER, 0));
                icon_el(app, CM_ICON_PANEL_LEFT, 14.0f,
                        ed->show_explorer ? cm_rgba(236, 236, 244, 255) : cm_rgba(110, 114, 134, 255));
            }
            CLAY(CLAY_ID("BtnTogglePrv"), {
                .layout = {
                    .padding = { 8, 8, 5, 5 }, .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                },
                .cornerRadius = CLAY_CORNER_RADIUS(6),
                .backgroundColor = Clay_Hovered() ? COL_HOVER : (ed->show_preview ? COL_ELEVATED : COL_CLEAR)
            }) {
                Clay_OnHover(on_ui_hover, reg_act(ACT_TOGGLE_PREVIEW, 0));
                icon_el(app, CM_ICON_PANEL_RIGHT, 14.0f,
                        ed->show_preview ? cm_rgba(236, 236, 244, 255) : cm_rgba(110, 114, 134, 255));
            }

            /* Status / error pill */
            char meta[96];
            snprintf(meta, sizeof(meta), "%zu err  ·  %.1fms", err_cnt, ed->last_reload_ms);
            CLAY(CLAY_ID("DiagPill"), {
                .layout = {
                    .padding = { 10, 10, 4, 4 }, .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                },
                .cornerRadius = CLAY_CORNER_RADIUS(12),
                .backgroundColor = err_cnt ? (Clay_Color){ 68, 22, 28, 255 } : (Clay_Color){ 18, 44, 32, 255 }
            }) {
                icon_el(app, err_cnt ? CM_ICON_ERROR : CM_ICON_CHECK, 13.0f,
                        err_cnt ? cm_rgba(248, 113, 113, 255) : cm_rgba(74, 222, 128, 255));
                CLAY_TEXT(frame_str(app, meta), CLAY_TEXT_CONFIG({
                    .fontId = CM_FONT_MONO, .fontSize = 11,
                    .textColor = err_cnt ? (Clay_Color){ 252, 165, 165, 255 } : COL_GREEN
                }));
            }
        }

        /* ======== MAIN 3-COLUMN WORKSPACE ======== */
        CLAY(CLAY_ID("Workspace"), {
            .layout = {
                .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0) },
                .padding = { 8, 8, 8, 8 },
                .childGap = 8
            }
        }) {
            /* ---- LEFT: FILE EXPLORER ---- */
            if (ed->show_explorer) {
                CLAY(CLAY_ID("Explorer"), {
                    .layout = {
                        .sizing = { .width = CLAY_SIZING_FIXED(244), .height = CLAY_SIZING_GROW(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .padding = { 8, 8, 8, 8 },
                        .childGap = 6
                    },
                    .cornerRadius = CLAY_CORNER_RADIUS(10),
                    .backgroundColor = COL_PANEL,
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = COL_BORDER }
                }) {
                    /* Explorer header + icon action bar */
                    CLAY(CLAY_ID("ExpHeader"), {
                        .layout = {
                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(28) },
                            .padding = { 4, 2, 0, 0 },
                            .childGap = 2,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY_TEXT(CLAY_STRING("FILES"), CLAY_TEXT_CONFIG({
                            .fontId = CM_FONT_UI, .fontSize = 11, .textColor = COL_DIM
                        }));
                        CLAY_AUTO_ID({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

                        struct { CMIconId ic; CMUIActionKind ak; bool active; const char *tip; } btns[] = {
                            { CM_ICON_NEW_FILE,   ACT_NEW_FILE,      false,                "New File (Ctrl+N)" },
                            { CM_ICON_NEW_FOLDER, ACT_NEW_FOLDER,    false,                "New Folder (F)" },
                            { CM_ICON_REFRESH,    ACT_REFRESH,       false,                "Refresh (Ctrl+R)" },
                            { CM_ICON_EYE,        ACT_TOGGLE_HIDDEN, ed->tree.show_hidden,
                              ed->tree.show_hidden ? "Hide Dotfiles (.)" : "Show Dotfiles (.)" }
                        };
                        for (int b = 0; b < 4; b++) {
                            CLAY(CLAY_IDI("ExpBtn", (uint32_t)b), {
                                .layout = {
                                    .sizing = { .width = CLAY_SIZING_FIXED(24), .height = CLAY_SIZING_FIXED(24) },
                                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                },
                                .cornerRadius = CLAY_CORNER_RADIUS(5),
                                .backgroundColor = Clay_Hovered() ? COL_HOVER
                                                 : (btns[b].active ? COL_ELEVATED : COL_CLEAR)
                            }) {
                                Clay_OnHover(on_ui_hover, reg_act(btns[b].ak, 0));
                                icon_el(app, btns[b].ic, 14.0f,
                                        btns[b].active ? cm_rgba(196, 146, 255, 255)
                                                       : cm_rgba(162, 166, 186, 255));
                                if (Clay_Hovered()) {
                                    Clay_FloatingAttachPointType ea = (b == 3)
                                        ? CLAY_ATTACH_POINT_RIGHT_TOP : CLAY_ATTACH_POINT_CENTER_TOP;
                                    Clay_FloatingAttachPointType pa = (b == 3)
                                        ? CLAY_ATTACH_POINT_RIGHT_BOTTOM : CLAY_ATTACH_POINT_CENTER_BOTTOM;
                                    CLAY(CLAY_IDI("ExpTip", (uint32_t)b), {
                                        .layout = { .padding = { 8, 8, 4, 4 } },
                                        .cornerRadius = CLAY_CORNER_RADIUS(5),
                                        .backgroundColor = (Clay_Color){ 28, 25, 42, 250 },
                                        .border = { .width = CLAY_BORDER_OUTSIDE(1),
                                                    .color = (Clay_Color){ 78, 70, 108, 255 } },
                                        .floating = {
                                            .offset = { 0, 6 },
                                            .zIndex = 200,
                                            .attachPoints = { .element = ea, .parent = pa },
                                            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
                                            .attachTo = CLAY_ATTACH_TO_PARENT,
                                            .clipTo = CLAY_CLIP_TO_NONE
                                        }
                                    }) {
                                        CLAY_TEXT(frame_str(app, btns[b].tip), CLAY_TEXT_CONFIG({
                                            .fontId = CM_FONT_UI, .fontSize = 11,
                                            .textColor = COL_TEXT,
                                            .wrapMode = CLAY_TEXT_WRAP_NONE
                                        }));
                                    }
                                }
                            }
                        }
                    }

                    /* Scrollable file list */
                    CLAY(CLAY_ID("ExpList"), {
                        .layout = {
                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                            .childGap = 2
                        },
                        .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
                    }) {
                        bool inline_creating = (app->inline_kind == INLINE_NEW_FILE ||
                                                app->inline_kind == INLINE_NEW_FOLDER);
                        bool inline_inserted = false;

                        for (size_t i = 0; i < ed->tree.count; i++) {
                            CMFileNode *n = ed->tree.items[i];
                            bool sel = (i == ed->tree_sel);
                            bool mod = (!n->is_dir && cm_ed_is_file_modified(ed, n->path));
                            bool is_root = (n->depth == 0);
                            bool is_renaming = (app->inline_kind == INLINE_RENAME &&
                                                strcmp(app->inline_target_path, n->path) == 0);
                            bool is_del_confirm = (!is_root && !is_renaming && app->confirm_del_path[0] &&
                                                   strcmp(app->confirm_del_path, n->path) == 0);
                            float indent = (float)(n->depth * 14);
                            if (indent > 70.0f) indent = 70.0f;

                            CLAY(CLAY_IDI("TreeRow", (uint32_t)i), {
                                .layout = {
                                    .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(26) },
                                    .padding = { (uint16_t)(6 + indent), 6, 0, 0 },
                                    .childGap = 5,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                },
                                .cornerRadius = CLAY_CORNER_RADIUS(6),
                                .backgroundColor = is_renaming
                                    ? COL_ELEVATED
                                    : (is_del_confirm
                                        ? (Clay_Color){ 64, 22, 30, 255 }
                                        : (sel
                                            ? (ed->focus == FOCUS_EXPLORER ? COL_ACTIVE : COL_ELEVATED)
                                            : (Clay_Hovered() ? COL_HOVER : COL_CLEAR)))
                            }) {
                                bool row_hov = Clay_Hovered();
                                bool show_del = (!is_root && !is_renaming && !is_del_confirm && (sel || row_hov));
                                float right_reserve = is_del_confirm ? 46.0f : (show_del ? 24.0f : 0.0f);
                                if (mod && !is_renaming) right_reserve += 12.0f;
                                float name_max_w = 228.0f - (6.0f + indent + 6.0f + 11.0f + 5.0f + 14.0f + 5.0f + right_reserve);

                                if (!is_renaming) {
                                    Clay_OnHover(on_ui_hover, reg_act(ACT_TREE_ROW, (int)i));
                                }
                                if (n->is_dir) {
                                    icon_el(app,
                                            n->is_expanded ? CM_ICON_CHEVRON_DOWN : CM_ICON_CHEVRON_RIGHT,
                                            11.0f, cm_rgba(128, 132, 152, 255));
                                } else {
                                    CLAY_AUTO_ID({
                                        .layout = { .sizing = { .width = CLAY_SIZING_FIXED(11) } }
                                    }) {}
                                }
                                icon_el(app, file_icon(n), 14.0f, file_icon_color(n));

                                if (is_renaming) {
                                    CMCustomPayload *ip = frame_payload(app, CM_CUSTOM_INLINE_INPUT,
                                                                        CM_ICON_RENAME,
                                                                        cm_rgba(255, 255, 255, 255));
                                    CLAY(CLAY_ID("InlineRenameInput"), {
                                        .layout = {
                                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(20) }
                                        },
                                        .custom = { .customData = ip }
                                    }) {}
                                } else {
                                    const char *disp_name = truncate_ui_label(app, n->name, 12.0f, name_max_w);
                                    CLAY_TEXT(frame_str(app, disp_name), CLAY_TEXT_CONFIG({
                                        .fontId = CM_FONT_UI,
                                        .fontSize = 12,
                                        .textColor = sel ? (Clay_Color){ 255, 255, 255, 255 }
                                                         : (n->is_dir ? COL_TEXT : COL_MUTED),
                                        .wrapMode = CLAY_TEXT_WRAP_NONE
                                    }));
                                    CLAY_AUTO_ID({
                                        .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } }
                                    }) {}
                                    if (mod) {
                                        CLAY_AUTO_ID({
                                            .layout = {
                                                .sizing = {
                                                    .width = CLAY_SIZING_FIXED(6),
                                                    .height = CLAY_SIZING_FIXED(6)
                                                }
                                            },
                                            .cornerRadius = CLAY_CORNER_RADIUS(3),
                                            .backgroundColor = COL_ACCENT
                                        }) {}
                                    }
                                    if (is_del_confirm) {
                                        CLAY(CLAY_IDI("RowDelYes", (uint32_t)i), {
                                            .layout = {
                                                .sizing = { .width = CLAY_SIZING_FIXED(18), .height = CLAY_SIZING_FIXED(18) },
                                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                            },
                                            .cornerRadius = CLAY_CORNER_RADIUS(4),
                                            .backgroundColor = Clay_Hovered() ? COL_ACCENT : (Clay_Color){ 120, 32, 42, 255 }
                                        }) {
                                            Clay_OnHover(on_ui_hover, reg_act(ACT_ROW_DELETE_YES, (int)i));
                                            icon_el(app, CM_ICON_CHECK, 11.0f, cm_rgba(255, 255, 255, 255));
                                        }
                                        CLAY(CLAY_IDI("RowDelNo", (uint32_t)i), {
                                            .layout = {
                                                .sizing = { .width = CLAY_SIZING_FIXED(18), .height = CLAY_SIZING_FIXED(18) },
                                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                            },
                                            .cornerRadius = CLAY_CORNER_RADIUS(4),
                                            .backgroundColor = Clay_Hovered() ? COL_HOVER : COL_ELEVATED
                                        }) {
                                            Clay_OnHover(on_ui_hover, reg_act(ACT_ROW_DELETE_NO, (int)i));
                                            icon_el(app, CM_ICON_CLOSE, 9.0f, cm_rgba(210, 214, 228, 255));
                                        }
                                    } else if (show_del) {
                                        CLAY(CLAY_IDI("RowDel", (uint32_t)i), {
                                            .layout = {
                                                .sizing = { .width = CLAY_SIZING_FIXED(18), .height = CLAY_SIZING_FIXED(18) },
                                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                            },
                                            .cornerRadius = CLAY_CORNER_RADIUS(4),
                                            .backgroundColor = Clay_Hovered() ? (Clay_Color){ 90, 28, 38, 255 } : COL_CLEAR
                                        }) {
                                            bool del_hov = Clay_Hovered();
                                            Clay_OnHover(on_ui_hover, reg_act(ACT_ROW_DELETE, (int)i));
                                            icon_el(app, CM_ICON_TRASH, 11.5f,
                                                    del_hov ? cm_rgba(252, 165, 165, 255)
                                                            : cm_rgba(148, 152, 172, 255));
                                        }
                                    }
                                }
                            }

                            /* Insert inline New File / New Folder input directly inside its target folder */
                            if (inline_creating && !inline_inserted &&
                                strcmp(n->path, app->inline_target_dir) == 0) {
                                float new_indent = (float)((n->depth + 1) * 14);
                                if (new_indent > 70.0f) new_indent = 70.0f;
                                bool is_dir_new = (app->inline_kind == INLINE_NEW_FOLDER);
                                CMCustomPayload *ip = frame_payload(app, CM_CUSTOM_INLINE_INPUT,
                                                                    CM_ICON_NEW_FILE,
                                                                    cm_rgba(255, 255, 255, 255));
                                CLAY(CLAY_ID("InlineCreateRow"), {
                                    .layout = {
                                        .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(26) },
                                        .padding = { (uint16_t)(6 + new_indent), 6, 0, 0 },
                                        .childGap = 5,
                                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                    },
                                    .cornerRadius = CLAY_CORNER_RADIUS(6),
                                    .backgroundColor = COL_ELEVATED
                                }) {
                                    CLAY_AUTO_ID({
                                        .layout = { .sizing = { .width = CLAY_SIZING_FIXED(11) } }
                                    }) {}
                                    icon_el(app,
                                            is_dir_new ? CM_ICON_FOLDER : CM_ICON_FILE_CM,
                                            14.0f,
                                            is_dir_new ? cm_rgba(196, 181, 253, 255)
                                                       : cm_rgba(248, 113, 113, 255));
                                    CLAY(CLAY_ID("InlineCreateInput"), {
                                        .layout = {
                                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(20) }
                                        },
                                        .custom = { .customData = ip }
                                    }) {}
                                }
                                inline_inserted = true;
                            }
                        }

                        if (inline_creating && !inline_inserted) {
                            bool is_dir_new = (app->inline_kind == INLINE_NEW_FOLDER);
                            CMCustomPayload *ip = frame_payload(app, CM_CUSTOM_INLINE_INPUT,
                                                                CM_ICON_NEW_FILE,
                                                                cm_rgba(255, 255, 255, 255));
                            CLAY(CLAY_ID("InlineCreateRowFallback"), {
                                .layout = {
                                    .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(26) },
                                    .padding = { 20, 6, 0, 0 },
                                    .childGap = 5,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                },
                                .cornerRadius = CLAY_CORNER_RADIUS(6),
                                .backgroundColor = COL_ELEVATED
                            }) {
                                CLAY_AUTO_ID({
                                    .layout = { .sizing = { .width = CLAY_SIZING_FIXED(11) } }
                                }) {}
                                icon_el(app,
                                        is_dir_new ? CM_ICON_FOLDER : CM_ICON_FILE_CM,
                                        14.0f,
                                        is_dir_new ? cm_rgba(196, 181, 253, 255)
                                                   : cm_rgba(248, 113, 113, 255));
                                CLAY(CLAY_ID("InlineCreateInputFallback"), {
                                    .layout = {
                                        .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(20) }
                                    },
                                    .custom = { .customData = ip }
                                }) {}
                            }
                        }
                    }
                }
            }

            /* ---- CENTER: TABS + (CODE | TIMELINE) ---- */
            CLAY(CLAY_ID("CenterPanel"), {
                .layout = {
                    .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .childGap = 6
                }
            }) {
                /* Top tab bar + right-aligned Code | Timeline switcher */
                CLAY(CLAY_ID("CenterHeader"), {
                    .layout = {
                        .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(34) },
                        .childGap = 8,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    /* Open file tabs */
                    CLAY(CLAY_ID("FileTabs"), {
                        .layout = {
                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0) },
                            .childGap = 4,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        },
                        .clip = { .horizontal = true, .childOffset = Clay_GetScrollOffset() }
                    }) {
                        for (size_t i = 0; i < ed->tab_count; i++) {
                            bool act = ((int)i == ed->active_tab && ed->center_view == VIEW_CODE);
                            CLAY(CLAY_IDI("FileTab", (uint32_t)i), {
                                .layout = {
                                    .sizing = { .height = CLAY_SIZING_FIXED(30) },
                                    .padding = { 10, 8, 0, 0 },
                                    .childGap = 6,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                },
                                .cornerRadius = CLAY_CORNER_RADIUS(7),
                                .backgroundColor = act ? COL_ELEVATED
                                                 : (Clay_Hovered() ? COL_HOVER : COL_PANEL),
                                .border = {
                                    .width = CLAY_BORDER_OUTSIDE(1),
                                    .color = act ? (Clay_Color){ 88, 62, 118, 255 } : COL_BORDER
                                }
                            }) {
                                Clay_OnHover(on_ui_hover, reg_act(ACT_OPEN_TAB, (int)i));
                                CMIconId ic = cm_ends_with(ed->tabs[i].name, ".cm")
                                    ? CM_ICON_FILE_CM : CM_ICON_FILE_GENERIC;
                                CMColor icol = cm_ends_with(ed->tabs[i].name, ".cm")
                                    ? cm_rgba(248, 113, 113, 255) : cm_rgba(148, 152, 170, 255);
                                icon_el(app, ic, 13.0f, icol);
                                CLAY_TEXT(frame_str(app, ed->tabs[i].name), CLAY_TEXT_CONFIG({
                                    .fontId = CM_FONT_UI, .fontSize = 12,
                                    .textColor = act ? COL_TEXT : COL_MUTED,
                                    .wrapMode = CLAY_TEXT_WRAP_NONE
                                }));
                                if (ed->tabs[i].modified) {
                                    CLAY_AUTO_ID({
                                        .layout = {
                                            .sizing = {
                                                .width = CLAY_SIZING_FIXED(6),
                                                .height = CLAY_SIZING_FIXED(6)
                                            }
                                        },
                                        .cornerRadius = CLAY_CORNER_RADIUS(3),
                                        .backgroundColor = COL_ACCENT
                                    }) {}
                                }
                                CLAY(CLAY_IDI("TabClose", (uint32_t)i), {
                                    .layout = {
                                        .sizing = {
                                            .width = CLAY_SIZING_FIXED(16),
                                            .height = CLAY_SIZING_FIXED(16)
                                        },
                                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                    },
                                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                                    .backgroundColor = Clay_Hovered() ? (Clay_Color){ 68, 40, 56, 255 } : COL_CLEAR
                                }) {
                                    Clay_OnHover(on_ui_hover, reg_act(ACT_CLOSE_TAB, (int)i));
                                    icon_el(app, CM_ICON_CLOSE, 9.0f, cm_rgba(150, 154, 174, 255));
                                }
                            }
                        }
                    }

                    /* Segmented View Switcher: [ Code | Timeline ] */
                    CLAY(CLAY_ID("ViewSwitcher"), {
                        .layout = {
                            .padding = { 3, 3, 3, 3 },
                            .childGap = 2,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        },
                        .cornerRadius = CLAY_CORNER_RADIUS(8),
                        .backgroundColor = COL_PANEL,
                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = COL_BORDER }
                    }) {
                        bool is_code = (ed->center_view == VIEW_CODE);
                        bool is_tl   = (ed->center_view == VIEW_TIMELINE);

                        CLAY(CLAY_ID("SwitchCode"), {
                            .layout = {
                                .padding = { 10, 10, 5, 5 }, .childGap = 5,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .backgroundColor = is_code ? COL_ACCENT
                                             : (Clay_Hovered() ? COL_HOVER : COL_CLEAR)
                        }) {
                            Clay_OnHover(on_ui_hover, reg_act(ACT_VIEW_CODE, 0));
                            icon_el(app, CM_ICON_CODE, 13.0f,
                                    is_code ? cm_rgba(255, 255, 255, 255)
                                            : cm_rgba(156, 160, 180, 255));
                            CLAY_TEXT(CLAY_STRING("Code"), CLAY_TEXT_CONFIG({
                                .fontId = CM_FONT_UI, .fontSize = 12,
                                .textColor = is_code ? (Clay_Color){ 255, 255, 255, 255 } : COL_MUTED
                            }));
                        }

                        CLAY(CLAY_ID("SwitchTimeline"), {
                            .layout = {
                                .padding = { 10, 10, 5, 5 }, .childGap = 5,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .backgroundColor = is_tl ? COL_VIOLET
                                             : (Clay_Hovered() ? COL_HOVER : COL_CLEAR)
                        }) {
                            Clay_OnHover(on_ui_hover, reg_act(ACT_VIEW_TIMELINE, 0));
                            icon_el(app, CM_ICON_TIMELINE, 13.0f,
                                    is_tl ? cm_rgba(255, 255, 255, 255)
                                          : cm_rgba(156, 160, 180, 255));
                            CLAY_TEXT(CLAY_STRING("Timeline"), CLAY_TEXT_CONFIG({
                                .fontId = CM_FONT_UI, .fontSize = 12,
                                .textColor = is_tl ? (Clay_Color){ 255, 255, 255, 255 } : COL_MUTED
                            }));
                        }
                    }
                }

                /* Timeline toolbar when Timeline tab is active */
                if (ed->center_view == VIEW_TIMELINE) {
                    CLAY(CLAY_ID("TLToolbar"), {
                        .layout = {
                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(32) },
                            .padding = { 10, 10, 0, 0 },
                            .childGap = 8,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        },
                        .cornerRadius = CLAY_CORNER_RADIUS(7),
                        .backgroundColor = COL_PANEL,
                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = COL_BORDER }
                    }) {
                        char tl_meta[128];
                        snprintf(tl_meta, sizeof(tl_meta), "%zu rows  ·  %.2fs  ·  zoom %.0f px/s",
                                 ed->tl_count, ed->duration, ed->tl_zoom);
                        CLAY_TEXT(frame_str(app, tl_meta), CLAY_TEXT_CONFIG({
                            .fontId = CM_FONT_MONO, .fontSize = 11, .textColor = COL_MUTED
                        }));

                        CLAY_AUTO_ID({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

                        if (ed->tl_selected >= 0 && (size_t)ed->tl_selected < ed->tl_count) {
                            CLAY(CLAY_ID("BtnJumpCode"), {
                                .layout = {
                                    .padding = { 8, 8, 4, 4 }, .childGap = 5,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                },
                                .cornerRadius = CLAY_CORNER_RADIUS(5),
                                .backgroundColor = Clay_Hovered() ? COL_HOVER : COL_ELEVATED
                            }) {
                                Clay_OnHover(on_ui_hover, reg_act(ACT_JUMP_SELECTED_TL, 0));
                                icon_el(app, CM_ICON_CODE, 12.0f, cm_rgba(196, 146, 255, 255));
                                CLAY_TEXT(CLAY_STRING("Jump to Code"), CLAY_TEXT_CONFIG({
                                    .fontId = CM_FONT_UI, .fontSize = 11, .textColor = COL_TEXT
                                }));
                            }
                        }

                        CLAY(CLAY_ID("BtnZoomOut"), {
                            .layout = {
                                .sizing = { .width = CLAY_SIZING_FIXED(24), .height = CLAY_SIZING_FIXED(22) },
                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .cornerRadius = CLAY_CORNER_RADIUS(5),
                            .backgroundColor = Clay_Hovered() ? COL_HOVER : COL_ELEVATED
                        }) {
                            Clay_OnHover(on_ui_hover, reg_act(ACT_ZOOM_OUT, 0));
                            icon_el(app, CM_ICON_MINUS, 12.0f, cm_rgba(206, 210, 224, 255));
                        }
                        CLAY(CLAY_ID("BtnZoomIn"), {
                            .layout = {
                                .sizing = { .width = CLAY_SIZING_FIXED(24), .height = CLAY_SIZING_FIXED(22) },
                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .cornerRadius = CLAY_CORNER_RADIUS(5),
                            .backgroundColor = Clay_Hovered() ? COL_HOVER : COL_ELEVATED
                        }) {
                            Clay_OnHover(on_ui_hover, reg_act(ACT_ZOOM_IN, 0));
                            icon_el(app, CM_ICON_PLUS, 12.0f, cm_rgba(206, 210, 224, 255));
                        }
                    }
                }

                /* Center interactive canvas: Code editor OR Multi-line Timeline */
                CMCustomKind ck = (ed->center_view == VIEW_CODE)
                    ? CM_CUSTOM_CODE_VIEW : CM_CUSTOM_TIMELINE_VIEW;
                CMCustomPayload *cp = frame_payload(app, ck, CM_ICON_CODE, cm_rgba(255, 255, 255, 255));
                CLAY(CLAY_ID("CenterCanvas"), {
                    .layout = {
                        .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0) }
                    },
                    .custom = { .customData = cp }
                }) {}
            }

            /* ---- RIGHT: LIVE VIEWPORT & DIAGNOSTICS ---- */
            if (ed->show_preview) {
                float prv_w = fmaxf(280.0f, (float)win_w * 0.31f);
                int out_w = (ed->project && ed->project->output.width > 0)
                    ? ed->project->output.width : 1920;
                int out_h = (ed->project && ed->project->output.height > 0)
                    ? ed->project->output.height : 1080;
                float aspect = (float)out_w / (float)out_h;
                if (aspect < 0.1f) aspect = 0.1f;
                if (aspect > 10.0f) aspect = 10.0f;
                float inner_w = prv_w - 24.0f;
                float max_vp_h = fmaxf(180.0f, (float)win_h - 280.0f);
                float vp_h = (aspect < 1.0f)
                    ? max_vp_h
                    : fminf(max_vp_h, fmaxf(160.0f, (inner_w - 16.0f) / aspect + 16.0f));
                char ratio_buf[24];
                format_aspect_ratio(out_w, out_h, ratio_buf, sizeof(ratio_buf));

                CLAY(CLAY_ID("PreviewPanel"), {
                    .layout = {
                        .sizing = { .width = CLAY_SIZING_FIXED(prv_w), .height = CLAY_SIZING_GROW(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .padding = { 12, 12, 12, 12 },
                        .childGap = 10
                    },
                    .cornerRadius = CLAY_CORNER_RADIUS(10),
                    .backgroundColor = COL_PANEL,
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = COL_BORDER }
                }) {
                    CLAY(CLAY_ID("PrvHeader"), {
                        .layout = {
                            .sizing = { .width = CLAY_SIZING_GROW(0) },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                            .childGap = 6
                        }
                    }) {
                        CLAY_TEXT(CLAY_STRING("VIEWPORT"), CLAY_TEXT_CONFIG({
                            .fontId = CM_FONT_UI, .fontSize = 11, .textColor = COL_DIM
                        }));
                        CLAY_AUTO_ID({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                        char vmeta[112];
                        snprintf(vmeta, sizeof(vmeta), "%dx%d (%s)  ·  %.2fs",
                                 out_w, out_h, ratio_buf, cur_sec);
                        CLAY_TEXT(frame_str(app, vmeta), CLAY_TEXT_CONFIG({
                            .fontId = CM_FONT_MONO, .fontSize = 11, .textColor = COL_MUTED
                        }));
                    }

                    CMCustomPayload *vp_p = frame_payload(app, CM_CUSTOM_VIEWPORT,
                                                          CM_ICON_EYE, cm_rgba(255, 255, 255, 255));
                    CLAY(CLAY_ID("ViewportCanvas"), {
                        .layout = {
                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(vp_h) }
                        },
                        .custom = { .customData = vp_p }
                    }) {}

                    /* Diagnostics card */
                    CLAY(CLAY_ID("DiagCard"), {
                        .layout = {
                            .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                            .padding = { 10, 10, 10, 10 },
                            .childGap = 6
                        },
                        .cornerRadius = CLAY_CORNER_RADIUS(8),
                        .backgroundColor = COL_SURFACE,
                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = COL_BORDER },
                        .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
                    }) {
                        CLAY_TEXT(CLAY_STRING("DIAGNOSTICS"), CLAY_TEXT_CONFIG({
                            .fontId = CM_FONT_UI, .fontSize = 10, .textColor = COL_DIM
                        }));
                        if (err_cnt == 0) {
                            CLAY(CLAY_ID("DiagOK"), {
                                .layout = { .childGap = 6, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                            }) {
                                icon_el(app, CM_ICON_CHECK, 13.0f, cm_rgba(74, 222, 128, 255));
                                CLAY_TEXT(CLAY_STRING("No errors — live preview synced"), CLAY_TEXT_CONFIG({
                                    .fontId = CM_FONT_UI, .fontSize = 12, .textColor = COL_GREEN
                                }));
                            }
                        } else if (ed->project) {
                            for (size_t i = 0; i < ed->project->diags.count && i < 8; i++) {
                                const CMDiagnostic *d = &ed->project->diags.items[i];
                                char dtxt[320];
                                snprintf(dtxt, sizeof(dtxt), "%s:%d:%d  %s",
                                         cm_path_basename(d->file), d->line, d->col, d->message);
                                CLAY_TEXT(frame_str(app, dtxt), CLAY_TEXT_CONFIG({
                                    .fontId = CM_FONT_MONO, .fontSize = 11,
                                    .textColor = d->is_error
                                        ? (Clay_Color){ 252, 165, 165, 255 }
                                        : (Clay_Color){ 253, 224, 71, 255 }
                                }));
                            }
                        }
                    }
                }
            }
        }

        /* ======== BOTTOM TRANSPORT / SCRUBBER BAR ======== */
        CLAY(CLAY_ID("TransportBar"), {
            .layout = {
                .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(48) },
                .padding = { 14, 14, 0, 0 },
                .childGap = 10,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = COL_SURFACE,
            .border = { .width = { .top = 1 }, .color = COL_BORDER }
        }) {
            CLAY(CLAY_ID("BtnStepBack"), {
                .layout = {
                    .sizing = { .width = CLAY_SIZING_FIXED(28), .height = CLAY_SIZING_FIXED(28) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .cornerRadius = CLAY_CORNER_RADIUS(6),
                .backgroundColor = Clay_Hovered() ? COL_HOVER : COL_ELEVATED
            }) {
                Clay_OnHover(on_ui_hover, reg_act(ACT_STEP_BACK, 0));
                icon_el(app, CM_ICON_STEP_BACK, 13.0f, cm_rgba(220, 222, 236, 255));
            }

            CLAY(CLAY_ID("BtnPlay"), {
                .layout = {
                    .sizing = { .width = CLAY_SIZING_FIXED(34), .height = CLAY_SIZING_FIXED(30) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .cornerRadius = CLAY_CORNER_RADIUS(7),
                .backgroundColor = ed->playing ? COL_VIOLET : COL_ACCENT
            }) {
                Clay_OnHover(on_ui_hover, reg_act(ACT_PLAY_PAUSE, 0));
                icon_el(app, ed->playing ? CM_ICON_PAUSE : CM_ICON_PLAY,
                        14.0f, cm_rgba(255, 255, 255, 255));
            }

            CLAY(CLAY_ID("BtnStepFwd"), {
                .layout = {
                    .sizing = { .width = CLAY_SIZING_FIXED(28), .height = CLAY_SIZING_FIXED(28) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .cornerRadius = CLAY_CORNER_RADIUS(6),
                .backgroundColor = Clay_Hovered() ? COL_HOVER : COL_ELEVATED
            }) {
                Clay_OnHover(on_ui_hover, reg_act(ACT_STEP_FWD, 0));
                icon_el(app, CM_ICON_STEP_FWD, 13.0f, cm_rgba(220, 222, 236, 255));
            }

            char tcode[64];
            snprintf(tcode, sizeof(tcode), "%05.2fs", cur_sec);
            CLAY_TEXT(frame_str(app, tcode), CLAY_TEXT_CONFIG({
                .fontId = CM_FONT_MONO, .fontSize = 12,
                .textColor = (Clay_Color){ 248, 113, 113, 255 }
            }));

            CMCustomPayload *sc_p = frame_payload(app, CM_CUSTOM_SCRUB_BAR,
                                                  CM_ICON_TIMELINE, cm_rgba(255, 255, 255, 255));
            CLAY(CLAY_ID("ScrubBar"), {
                .layout = {
                    .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(26) }
                },
                .custom = { .customData = sc_p }
            }) {}

            char fcode[64];
            snprintf(fcode, sizeof(fcode), "%d / %d  @ %dfps",
                     ed->frame, ed->total_frames, ed->fps);
            CLAY_TEXT(frame_str(app, fcode), CLAY_TEXT_CONFIG({
                .fontId = CM_FONT_MONO, .fontSize = 11, .textColor = COL_MUTED
            }));
        }

        /* ======== STATUS BAR ======== */
        CLAY(CLAY_ID("StatusBar"), {
            .layout = {
                .sizing = { .width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(26) },
                .padding = { 12, 12, 0, 0 },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                .childGap = 8
            },
            .backgroundColor = (Clay_Color){ 24, 20, 34, 255 },
            .border = { .width = { .top = 1 }, .color = COL_BORDER }
        }) {
            CLAY_TEXT(frame_str(app, ed->status_msg), CLAY_TEXT_CONFIG({
                .fontId = CM_FONT_UI, .fontSize = 11, .textColor = COL_MUTED
            }));
            CLAY_AUTO_ID({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
            if (ed->focus == FOCUS_EXPLORER) {
                CLAY_TEXT(CLAY_STRING("Double-click / F2: Rename  ·  Trash: Delete"), CLAY_TEXT_CONFIG({
                    .fontId = CM_FONT_UI, .fontSize = 11, .textColor = COL_DIM
                }));
            } else {
                CMTab *at = cm_ed_active_tab(ed);
                if (at && ed->center_view == VIEW_CODE) {
                    char curbuf[96];
                    int r0, c0, r1, c1;
                    if (cm_ed_get_selection(at, &r0, &c0, &r1, &c1)) {
                        snprintf(curbuf, sizeof(curbuf), "Ln %d, Col %d (sel %d lines)",
                                 at->cur_row + 1, at->cur_col + 1, r1 - r0 + 1);
                    } else {
                        snprintf(curbuf, sizeof(curbuf), "Ln %d, Col %d",
                                 at->cur_row + 1, at->cur_col + 1);
                    }
                    CLAY_TEXT(frame_str(app, curbuf), CLAY_TEXT_CONFIG({
                        .fontId = CM_FONT_MONO, .fontSize = 11, .textColor = COL_DIM
                    }));
                }
            }
        }
    }
}

/* ---- Helpers for clipboard & scrub ---- */
static void scrub_at_box(CMStudioApp *app, SDL_FRect box, float mx) {
    if (box.w < 1.0f) return;
    double frac = (double)(mx - box.x) / (double)box.w;
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    cm_ed_set_frame(&app->ed, (int)round(frac * app->ed.total_frames));
}

static void scrub_timeline_x(CMStudioApp *app, float mx) {
    float lane_x = app->tl_rect.x + TL_HDR_W;
    double sec = app->ed.tl_scroll_x + (double)(mx - lane_x) / app->ed.tl_zoom;
    if (sec < 0.0) sec = 0.0;
    if (sec > app->ed.duration) sec = app->ed.duration;
    int fps = app->ed.fps > 0 ? app->ed.fps : 60;
    cm_ed_set_frame(&app->ed, (int)round(sec * fps));
}

static int tl_item_at_y(const CMEditorState *ed, SDL_FRect box, float my) {
    float rel = my - (box.y + TL_RULER_H) + (float)ed->tl_scroll_y;
    if (rel < 0.0f) return -1;
    int target_vis = (int)floorf(rel / TL_ROW_H);
    int vis = 0;
    for (size_t i = 0; i < ed->tl_count; i++) {
        if (!cm_ed_tl_item_visible(ed, i)) continue;
        if (vis == target_vis) return (int)i;
        vis++;
    }
    return -1;
}

static void do_copy(CMStudioApp *app, bool cut) {
    char *sel = cm_ed_get_selected_text(&app->ed);
    if (!sel) return;
    free(app->ed.clipboard);
    app->ed.clipboard = cm_strdup(sel);
    SDL_SetClipboardText(sel);
    free(sel);
    if (cut) {
        cm_ed_delete_selection(&app->ed);
        snprintf(app->ed.status_msg, sizeof(app->ed.status_msg), "Cut selection");
    } else {
        snprintf(app->ed.status_msg, sizeof(app->ed.status_msg), "Copied selection");
    }
}

static void do_paste(CMStudioApp *app) {
    char *clip = SDL_GetClipboardText();
    if (clip && *clip) {
        cm_ed_insert_text(&app->ed, clip);
        SDL_free(clip);
    } else {
        if (clip) SDL_free(clip);
        if (app->ed.clipboard) cm_ed_insert_text(&app->ed, app->ed.clipboard);
    }
}

/* ---- Entry Point ---- */
int cm_run_sdl_editor(const char *start_path) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "clawmotion: SDL_Init failed: %s\n", SDL_GetError());
        return -1;
    }

    int win_w = 1360, win_h = 800;
    SDL_Window *win = SDL_CreateWindow(
        "ClawMotion Studio",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        win_w, win_h,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    if (!win) {
        fprintf(stderr, "clawmotion: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return -1;
    }

    SDL_Renderer *ren = SDL_CreateRenderer(win, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);

    int draw_w = win_w, draw_h = win_h;
    SDL_GetRendererOutputSize(ren, &draw_w, &draw_h);
    float dpi = (win_w > 0) ? (float)draw_w / (float)win_w : 1.0f;

    CMStudioApp app;
    memset(&app, 0, sizeof(app));
    app.ren = ren;
    app.code_font_px   = 13.5f;
    app.code_gutter_w  = 56.0f;
    app.last_tl_click_idx = -1;
    app.last_tree_click_idx = -1;
    app.blink_reset_ms = cm_now_ms();
    g_app = &app;

    cm_font_sys_init(&app.fonts, ren, dpi);
    app.code_line_h = floorf(cm_font_line_height(&app.fonts, CM_FONT_MONO, app.code_font_px) + 5.0f);
    app.code_char_w = cm_font_mono_advance(&app.fonts, app.code_font_px);

    cm_clay_sdl_init(&app.clay_r, ren, &app.fonts, dpi);

    uint64_t clay_mem_sz = Clay_MinMemorySize();
    void *clay_mem = malloc((size_t)clay_mem_sz);
    Clay_Arena clay_arena = Clay_CreateArenaWithCapacityAndMemory((size_t)clay_mem_sz, clay_mem);
    Clay_Initialize(clay_arena,
                    (Clay_Dimensions){ (float)win_w, (float)win_h },
                    (Clay_ErrorHandler){ .errorHandlerFunction = handle_clay_error, .userData = NULL });
    Clay_SetMeasureTextFunction(cm_clay_measure_text, &app.fonts);

    cm_ed_init(&app.ed, start_path);
    SDL_StartTextInput();

    double prev_ms = cm_now_ms();

    while (!app.ed.quit) {
        double now_ms = cm_now_ms();
        float dt = (float)((now_ms - prev_ms) / 1000.0);
        if (dt > 0.1f) dt = 0.016f;
        prev_ms = now_ms;

        float wheel_x = 0.0f, wheel_y = 0.0f;
        g_left_clicked = false;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                app.ed.quit = true;
            } else if (ev.type == SDL_WINDOWEVENT &&
                       (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        ev.window.event == SDL_WINDOWEVENT_RESIZED)) {
                SDL_GetWindowSize(win, &win_w, &win_h);
                SDL_GetRendererOutputSize(ren, &draw_w, &draw_h);
                dpi = (win_w > 0) ? (float)draw_w / (float)win_w : 1.0f;
                cm_font_sys_set_dpi(&app.fonts, dpi);
                cm_clay_sdl_set_dpi(&app.clay_r, dpi);
                app.code_line_h = floorf(cm_font_line_height(&app.fonts, CM_FONT_MONO, app.code_font_px) + 5.0f);
                app.code_char_w = cm_font_mono_advance(&app.fonts, app.code_font_px);
            } else if (ev.type == SDL_MOUSEMOTION) {
                app.mouse_x = (float)ev.motion.x;
                app.mouse_y = (float)ev.motion.y;
                if (app.selecting_code) {
                    int r, c;
                    code_pos_from_mouse(&app, app.mouse_x, app.mouse_y, &r, &c);
                    cm_ed_set_cursor(&app.ed, r, c, true);
                    cm_ed_ensure_visible(&app.ed, app.code_vis_rows, app.code_vis_cols);
                    app.blink_reset_ms = now_ms;
                } else if (app.scrubbing_bottom) {
                    scrub_at_box(&app, app.scrub_rect, app.mouse_x);
                } else if (app.scrubbing_tl) {
                    scrub_timeline_x(&app, app.mouse_x);
                }
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                app.mouse_down       = false;
                app.selecting_code   = false;
                app.scrubbing_bottom = false;
                app.scrubbing_tl     = false;
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                app.mouse_x    = (float)ev.button.x;
                app.mouse_y    = (float)ev.button.y;
                app.mouse_down = true;
                g_left_clicked = true;
                app.inline_skip_row_click = false;
                SDL_Keymod mod = SDL_GetModState();
                bool shift = (mod & KMOD_SHIFT) != 0;

                if (app.inline_kind != INLINE_NONE) {
                    if (pt_in_f(app.mouse_x, app.mouse_y, app.inline_rect)) {
                        app.inline_sel_all = false;
                        app.inline_cursor = inline_pos_from_mouse(&app, app.mouse_x);
                        app.blink_reset_ms = now_ms;
                        g_left_clicked = false;
                        continue;
                    }
                    inline_commit(&app);
                    app.inline_skip_row_click = true;
                }

                if (pt_in_f(app.mouse_x, app.mouse_y, app.scrub_rect)) {
                    app.ed.focus = FOCUS_TIMELINE;
                    app.scrubbing_bottom = true;
                    scrub_at_box(&app, app.scrub_rect, app.mouse_x);
                    g_left_clicked = false;
                } else if (app.ed.center_view == VIEW_CODE &&
                           pt_in_f(app.mouse_x, app.mouse_y, app.code_rect)) {
                    app.ed.focus = FOCUS_EDITOR;
                    int r, c;
                    code_pos_from_mouse(&app, app.mouse_x, app.mouse_y, &r, &c);
                    if (now_ms - app.last_click_ms < 360.0 &&
                        r == app.last_click_row && abs(c - app.last_click_col) <= 2) {
                        app.click_streak++;
                    } else {
                        app.click_streak = 1;
                    }
                    app.last_click_ms  = now_ms;
                    app.last_click_row = r;
                    app.last_click_col = c;
                    if (app.click_streak == 2) {
                        cm_ed_select_word_at(&app.ed, r, c);
                    } else if (app.click_streak >= 3) {
                        cm_ed_select_line(&app.ed, r);
                        app.click_streak = 0;
                    } else {
                        cm_ed_set_cursor(&app.ed, r, c, shift);
                        app.selecting_code = true;
                    }
                    app.blink_reset_ms = now_ms;
                    g_left_clicked = false;
                } else if (app.ed.center_view == VIEW_TIMELINE &&
                           pt_in_f(app.mouse_x, app.mouse_y, app.tl_rect)) {
                    app.ed.focus = FOCUS_TIMELINE;
                    float lane_x = app.tl_rect.x + TL_HDR_W;
                    if (app.mouse_y < app.tl_rect.y + TL_RULER_H && app.mouse_x >= lane_x) {
                        app.scrubbing_tl = true;
                        scrub_timeline_x(&app, app.mouse_x);
                    } else {
                        int idx = tl_item_at_y(&app.ed, app.tl_rect, app.mouse_y);
                        if (idx >= 0) {
                            CMTimelineItem *it = &app.ed.tl_items[idx];
                            app.ed.tl_selected = idx;
                            /* Clicking chevron area collapses/expands group */
                            float chev_x = app.tl_rect.x + 10.0f + (float)it->depth * 14.0f;
                            if (it->has_children && app.mouse_x >= chev_x - 4.0f &&
                                app.mouse_x <= chev_x + 18.0f) {
                                cm_ed_tl_toggle_collapse(&app.ed, it->key);
                            } else if (app.last_tl_click_idx == idx &&
                                       now_ms - app.last_tl_click_ms < 380.0) {
                                cm_ed_jump_to(&app.ed, it->file, it->line);
                            }
                            app.last_tl_click_idx = idx;
                            app.last_tl_click_ms  = now_ms;
                        }
                    }
                    g_left_clicked = false;
                }
            } else if (ev.type == SDL_MOUSEWHEEL) {
                SDL_Keymod mod = SDL_GetModState();
                bool accel = (mod & (KMOD_CTRL | KMOD_GUI)) != 0;
                if (app.ed.center_view == VIEW_TIMELINE &&
                    pt_in_f(app.mouse_x, app.mouse_y, app.tl_rect)) {
                    if (accel) {
                        app.ed.tl_zoom = fmax(40.0, fmin(420.0,
                            app.ed.tl_zoom * (ev.wheel.y > 0 ? 1.15 : 0.87)));
                    } else {
                        app.ed.tl_scroll_y -= (double)ev.wheel.y * 28.0;
                        if (app.ed.tl_scroll_y < 0.0) app.ed.tl_scroll_y = 0.0;
                        app.ed.tl_scroll_x -= (double)ev.wheel.x * 0.25;
                        if (app.ed.tl_scroll_x < 0.0) app.ed.tl_scroll_x = 0.0;
                    }
                } else if (app.ed.center_view == VIEW_CODE &&
                           pt_in_f(app.mouse_x, app.mouse_y, app.code_rect)) {
                    CMTab *t = cm_ed_active_tab(&app.ed);
                    if (t) {
                        t->scroll_y -= ev.wheel.y * 3;
                        if (t->scroll_y < 0) t->scroll_y = 0;
                        if ((size_t)t->scroll_y >= t->line_count) {
                            t->scroll_y = (int)t->line_count - 1;
                        }
                        t->scroll_x += ev.wheel.x * 3;
                        if (t->scroll_x < 0) t->scroll_x = 0;
                    }
                } else {
                    wheel_x = (float)ev.wheel.x * 14.0f;
                    wheel_y = (float)ev.wheel.y * 24.0f;
                }
            } else if (ev.type == SDL_TEXTINPUT) {
                if (app.inline_kind != INLINE_NONE) {
                    SDL_Keymod mod = SDL_GetModState();
                    if (!(mod & (KMOD_CTRL | KMOD_GUI))) {
                        inline_insert_text(&app, ev.text.text);
                    }
                } else if (app.ed.focus == FOCUS_EDITOR && app.ed.center_view == VIEW_CODE) {
                    SDL_Keymod mod = SDL_GetModState();
                    if (!(mod & (KMOD_CTRL | KMOD_GUI))) {
                        for (const char *p = ev.text.text; *p; p++) {
                            if ((unsigned char)*p >= 32 && (unsigned char)*p < 127) {
                                cm_ed_insert_char(&app.ed, *p);
                            }
                        }
                        cm_ed_ensure_visible(&app.ed, app.code_vis_rows, app.code_vis_cols);
                        app.blink_reset_ms = now_ms;
                    }
                } else if (ev.text.text[0] == ' ') {
                    app.ed.playing = !app.ed.playing;
                    app.ed.last_play_ms = cm_now_ms();
                } else if (app.ed.focus == FOCUS_EXPLORER) {
                    char ch = ev.text.text[0];
                    if (ch == 'n') begin_inline_new(&app, INLINE_NEW_FILE);
                    else if (ch == 'N' || ch == 'f') begin_inline_new(&app, INLINE_NEW_FOLDER);
                    else if (ch == 'r') begin_inline_rename(&app, cm_ftree_get(&app.ed.tree, app.ed.tree_sel));
                    else if (ch == 'd') {
                        CMFileNode *n = cm_ftree_get(&app.ed.tree, app.ed.tree_sel);
                        if (n && n->depth > 0) {
                            cm_strcopy(app.confirm_del_path, sizeof(app.confirm_del_path), n->path);
                        }
                    }
                    else if (ch == '.') {
                        app.ed.tree.show_hidden = !app.ed.tree.show_hidden;
                        cm_ftree_refresh(&app.ed.tree);
                    }
                }
            } else if (ev.type == SDL_KEYDOWN) {
                SDL_Keycode sym = ev.key.keysym.sym;
                SDL_Keymod mod  = (SDL_Keymod)ev.key.keysym.mod;
                bool accel = (mod & (KMOD_CTRL | KMOD_GUI)) != 0;
                bool shift = (mod & KMOD_SHIFT) != 0;
                bool alt   = (mod & KMOD_ALT) != 0;

                if (app.inline_kind != INLINE_NONE) {
                    if (sym == SDLK_ESCAPE) {
                        inline_cancel(&app);
                    } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                        inline_commit(&app);
                    } else if (sym == SDLK_BACKSPACE) {
                        inline_backspace(&app);
                    } else if (sym == SDLK_DELETE) {
                        inline_delete(&app);
                    } else if (sym == SDLK_LEFT) {
                        if (app.inline_sel_all) {
                            app.inline_sel_all = false;
                            app.inline_cursor = 0;
                        } else if (app.inline_cursor > 0) {
                            app.inline_cursor--;
                        }
                        app.blink_reset_ms = now_ms;
                    } else if (sym == SDLK_RIGHT) {
                        int len = (int)strlen(app.inline_buf);
                        if (app.inline_sel_all) {
                            app.inline_sel_all = false;
                            app.inline_cursor = len;
                        } else if (app.inline_cursor < len) {
                            app.inline_cursor++;
                        }
                        app.blink_reset_ms = now_ms;
                    } else if (sym == SDLK_HOME) {
                        app.inline_sel_all = false;
                        app.inline_cursor = 0;
                        app.blink_reset_ms = now_ms;
                    } else if (sym == SDLK_END) {
                        app.inline_sel_all = false;
                        app.inline_cursor = (int)strlen(app.inline_buf);
                        app.blink_reset_ms = now_ms;
                    } else if (accel && sym == SDLK_a) {
                        app.inline_sel_all = (app.inline_buf[0] != '\0');
                        app.inline_cursor = (int)strlen(app.inline_buf);
                        app.blink_reset_ms = now_ms;
                    } else if (accel && (sym == SDLK_c || sym == SDLK_x)) {
                        if (app.inline_buf[0]) {
                            SDL_SetClipboardText(app.inline_buf);
                            if (sym == SDLK_x && app.inline_sel_all) {
                                app.inline_buf[0] = '\0';
                                app.inline_cursor = 0;
                                app.inline_sel_all = false;
                            }
                        }
                    } else if (accel && sym == SDLK_v) {
                        char *clip = SDL_GetClipboardText();
                        if (clip && *clip) inline_insert_text(&app, clip);
                        if (clip) SDL_free(clip);
                    }
                    continue;
                }

                /* Global shortcuts */
                if (accel && sym == SDLK_q) { app.ed.quit = true; continue; }
                if (accel && sym == SDLK_s) { cm_ed_save_active(&app.ed); continue; }
                if (accel && sym == SDLK_b) { app.ed.show_explorer = !app.ed.show_explorer; continue; }
                if (accel && sym == SDLK_p) { app.ed.show_preview = !app.ed.show_preview; continue; }
                if (accel && sym == SDLK_n) { begin_inline_new(&app, INLINE_NEW_FILE); continue; }
                if (accel && sym == SDLK_1) {
                    app.ed.center_view = VIEW_CODE;
                    app.ed.focus = FOCUS_EDITOR;
                    continue;
                }
                if (accel && sym == SDLK_2) {
                    app.ed.center_view = VIEW_TIMELINE;
                    app.ed.focus = FOCUS_TIMELINE;
                    cm_ed_rebuild_timeline(&app.ed);
                    continue;
                }
                if (accel && sym == SDLK_r) {
                    cm_ftree_refresh(&app.ed.tree);
                    cm_ed_recompile(&app.ed);
                    continue;
                }
                if (accel && sym == SDLK_w && app.ed.active_tab >= 0) {
                    cm_ed_close_tab(&app.ed, app.ed.active_tab);
                    continue;
                }

                /* Code editor shortcuts & editing */
                if (app.ed.focus == FOCUS_EDITOR && app.ed.center_view == VIEW_CODE) {
                    app.blink_reset_ms = now_ms;
                    if (accel && sym == SDLK_z) {
                        if (shift) cm_ed_redo(&app.ed);
                        else       cm_ed_undo(&app.ed);
                    } else if (accel && sym == SDLK_y) {
                        cm_ed_redo(&app.ed);
                    } else if (accel && sym == SDLK_a) {
                        cm_ed_select_all(&app.ed);
                    } else if (accel && sym == SDLK_c) {
                        do_copy(&app, false);
                    } else if (accel && sym == SDLK_x) {
                        do_copy(&app, true);
                    } else if (accel && sym == SDLK_v) {
                        do_paste(&app);
                    } else if (sym == SDLK_TAB) {
                        cm_ed_indent_selection(&app.ed, shift);
                    } else if (sym == SDLK_UP) {
                        cm_ed_move_cursor_ext(&app.ed, -1, 0, shift);
                    } else if (sym == SDLK_DOWN) {
                        cm_ed_move_cursor_ext(&app.ed, 1, 0, shift);
                    } else if (sym == SDLK_LEFT) {
                        if (accel || alt) cm_ed_move_word(&app.ed, -1, shift);
                        else              cm_ed_move_cursor_ext(&app.ed, 0, -1, shift);
                    } else if (sym == SDLK_RIGHT) {
                        if (accel || alt) cm_ed_move_word(&app.ed, 1, shift);
                        else              cm_ed_move_cursor_ext(&app.ed, 0, 1, shift);
                    } else if (sym == SDLK_HOME) {
                        cm_ed_move_home_ext(&app.ed, shift);
                    } else if (sym == SDLK_END) {
                        cm_ed_move_end_ext(&app.ed, shift);
                    } else if (sym == SDLK_PAGEUP) {
                        cm_ed_move_cursor_ext(&app.ed, -app.code_vis_rows, 0, shift);
                    } else if (sym == SDLK_PAGEDOWN) {
                        cm_ed_move_cursor_ext(&app.ed, app.code_vis_rows, 0, shift);
                    } else if (sym == SDLK_RETURN) {
                        cm_ed_insert_newline(&app.ed);
                    } else if (sym == SDLK_BACKSPACE) {
                        cm_ed_backspace(&app.ed);
                    } else if (sym == SDLK_DELETE) {
                        cm_ed_delete_char(&app.ed);
                    }
                    cm_ed_ensure_visible(&app.ed, app.code_vis_rows, app.code_vis_cols);
                } else if (app.ed.focus == FOCUS_TIMELINE) {
                    if (sym == SDLK_LEFT) cm_ed_step_frame(&app.ed, shift ? -10 : -1);
                    else if (sym == SDLK_RIGHT) cm_ed_step_frame(&app.ed, shift ? 10 : 1);
                    else if (sym == SDLK_HOME) cm_ed_set_frame(&app.ed, 0);
                    else if (sym == SDLK_END) cm_ed_set_frame(&app.ed, app.ed.total_frames);
                    else if (sym == SDLK_RETURN && app.ed.tl_selected >= 0) {
                        const CMTimelineItem *it = &app.ed.tl_items[app.ed.tl_selected];
                        cm_ed_jump_to(&app.ed, it->file, it->line);
                    }
                } else if (app.ed.focus == FOCUS_EXPLORER) {
                    if (sym == SDLK_UP && app.ed.tree_sel > 0) app.ed.tree_sel--;
                    else if (sym == SDLK_DOWN && app.ed.tree_sel + 1 < app.ed.tree.count) app.ed.tree_sel++;
                    else if (sym == SDLK_LEFT) {
                        CMFileNode *n = cm_ftree_get(&app.ed.tree, app.ed.tree_sel);
                        if (n && n->is_dir && n->is_expanded) {
                            cm_ftree_toggle_expand(&app.ed.tree, n);
                        }
                    } else if (sym == SDLK_RIGHT) {
                        CMFileNode *n = cm_ftree_get(&app.ed.tree, app.ed.tree_sel);
                        if (n && n->is_dir && !n->is_expanded) {
                            cm_ftree_toggle_expand(&app.ed.tree, n);
                        }
                    } else if (sym == SDLK_F2) {
                        begin_inline_rename(&app, cm_ftree_get(&app.ed.tree, app.ed.tree_sel));
                    } else if (sym == SDLK_RETURN) {
                        CMFileNode *n = cm_ftree_get(&app.ed.tree, app.ed.tree_sel);
                        if (n) {
                            if (n->is_dir) cm_ftree_toggle_expand(&app.ed.tree, n);
                            else {
                                cm_ed_open_file(&app.ed, n->path);
                                app.ed.center_view = VIEW_CODE;
                                app.ed.focus = FOCUS_EDITOR;
                            }
                        }
                    } else if (sym == SDLK_DELETE) {
                        CMFileNode *n = cm_ftree_get(&app.ed.tree, app.ed.tree_sel);
                        if (n && n->depth > 0) {
                            cm_strcopy(app.confirm_del_path, sizeof(app.confirm_del_path), n->path);
                        }
                    } else if (sym == SDLK_ESCAPE) {
                        app.confirm_del_path[0] = '\0';
                    }
                }
            }
        }

        /* Auto-scroll while drag-selecting above/below editor bounds */
        if (app.selecting_code) {
            CMTab *t = cm_ed_active_tab(&app.ed);
            if (t) {
                if (app.mouse_y < app.code_rect.y + 8.0f && t->scroll_y > 0) {
                    t->scroll_y--;
                    int r, c;
                    code_pos_from_mouse(&app, app.mouse_x, app.mouse_y, &r, &c);
                    cm_ed_set_cursor(&app.ed, r, c, true);
                } else if (app.mouse_y > app.code_rect.y + app.code_rect.h - 10.0f &&
                           (size_t)(t->scroll_y + app.code_vis_rows) < t->line_count) {
                    t->scroll_y++;
                    int r, c;
                    code_pos_from_mouse(&app, app.mouse_x, app.mouse_y, &r, &c);
                    cm_ed_set_cursor(&app.ed, r, c, true);
                }
            }
        }

        cm_ed_tick_recompile(&app.ed);
        cm_ed_tick_playback(&app.ed);

        /* Feed Clay pointer/scroll state and build layout */
        Clay_SetLayoutDimensions((Clay_Dimensions){ (float)win_w, (float)win_h });
        g_pending_action = NULL;
        Clay_SetPointerState((Clay_Vector2){ app.mouse_x, app.mouse_y }, app.mouse_down);
        if (g_left_clicked) {
            if (app.inline_skip_row_click && g_pending_action &&
                (g_pending_action->kind == ACT_TREE_ROW ||
                 g_pending_action->kind == ACT_ROW_DELETE ||
                 g_pending_action->kind == ACT_ROW_DELETE_YES ||
                 g_pending_action->kind == ACT_ROW_DELETE_NO)) {
                g_pending_action = NULL;
            }
            app.inline_skip_row_click = false;

            if (g_pending_action) {
                dispatch_ui_action(&app, g_pending_action);
                g_pending_action = NULL;
            } else if (app.confirm_del_path[0]) {
                app.confirm_del_path[0] = '\0';
            }
            g_left_clicked = false;
        }
        Clay_UpdateScrollContainers(false, (Clay_Vector2){ wheel_x, wheel_y }, dt);

        build_layout(&app, win_w, win_h);
        Clay_RenderCommandArray cmds = Clay_EndLayout(dt);

        SDL_SetRenderDrawColor(ren, 10, 10, 14, 255);
        SDL_RenderClear(ren);
        cm_clay_sdl_render(&app.clay_r, cmds, custom_draw_cb, &app);
        SDL_RenderPresent(ren);
        SDL_Delay(10);
    }

    SDL_StopTextInput();
    cm_ed_free(&app.ed);
    cm_fb_free(app.vp_fb);
    if (app.vp_tex) SDL_DestroyTexture(app.vp_tex);
    cm_clay_sdl_free(&app.clay_r);
    cm_font_sys_free(&app.fonts);
    free(clay_mem);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

#endif
