#include "editor/editor_state.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void line_init(CMTextLine *ln, const char *s, size_t n) {
    ln->cap  = n + 16;
    ln->len  = n;
    ln->data = (char *)malloc(ln->cap);
    if (n > 0) memcpy(ln->data, s, n);
    ln->data[n] = '\0';
}

static void line_free(CMTextLine *ln) {
    free(ln->data);
    ln->data = NULL;
    ln->len  = 0;
    ln->cap  = 0;
}

static void line_reserve(CMTextLine *ln, size_t need) {
    if (need + 1 <= ln->cap) return;
    size_t nc = ln->cap ? ln->cap * 2 : 32;
    while (nc < need + 1) nc *= 2;
    ln->data = (char *)realloc(ln->data, nc);
    ln->cap  = nc;
}

static void tab_free(CMTab *tab) {
    for (size_t i = 0; i < tab->line_count; i++) line_free(&tab->lines[i]);
    free(tab->lines);
    tab->lines      = NULL;
    tab->line_count = 0;
}

static void tab_load_string(CMTab *tab, const char *text) {
    tab_free(tab);
    if (!text) text = "";
    const char *p = text;
    for (;;) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n > 0 && p[n - 1] == '\r') n--;
        tab->lines = (CMTextLine *)realloc(tab->lines, (tab->line_count + 1) * sizeof(CMTextLine));
        line_init(&tab->lines[tab->line_count++], p, n);
        if (!nl) break;
        p = nl + 1;
    }
    if (tab->line_count == 0) {
        tab->lines = (CMTextLine *)malloc(sizeof(CMTextLine));
        line_init(&tab->lines[0], "", 0);
        tab->line_count = 1;
    }
}

char *cm_ed_tab_to_string(const CMTab *tab, size_t *out_len) {
    StrBuf sb;
    sb_init(&sb);
    for (size_t i = 0; i < tab->line_count; i++) {
        sb_append_len(&sb, tab->lines[i].data, tab->lines[i].len);
        if (i + 1 < tab->line_count) sb_append_char(&sb, '\n');
    }
    if (out_len) *out_len = sb.len;
    return sb.data ? sb.data : cm_strdup("");
}

CMTab *cm_ed_active_tab(CMEditorState *ed) {
    if (!ed || ed->active_tab < 0 || (size_t)ed->active_tab >= ed->tab_count) return NULL;
    return &ed->tabs[ed->active_tab];
}

bool cm_ed_is_file_modified(const CMEditorState *ed, const char *path) {
    for (size_t i = 0; i < ed->tab_count; i++) {
        if (strcmp(ed->tabs[i].path, path) == 0) return ed->tabs[i].modified;
    }
    return false;
}

void cm_ed_recompile(CMEditorState *ed) {
    if (!ed) return;
    CMTab *tab = cm_ed_active_tab(ed);
    char *ov = NULL;
    const char *ov_path = NULL;
    if (tab && cm_ends_with(tab->path, ".cm")) {
        ov = cm_ed_tab_to_string(tab, NULL);
        ov_path = tab->path;
    }

    cm_project_free(ed->project);
    ed->project = cm_project_load(ed->root_dir, ov_path, ov);
    free(ov);

    ed->duration     = cm_project_duration(ed->project);
    ed->fps          = (ed->project->output.fps > 0) ? ed->project->output.fps : 60;
    ed->total_frames = (int)(ed->duration * ed->fps);
    if (ed->total_frames < 1) ed->total_frames = 1;
    if (ed->frame > ed->total_frames) ed->frame = ed->total_frames;
    ed->last_reload_ms = ed->project->load_ms;
}

bool cm_ed_open_file(CMEditorState *ed, const char *path) {
    if (!ed || !path || cm_is_dir(path)) return false;
    char abs_path[CM_MAX_PATH];
    cm_abspath(path, abs_path, sizeof(abs_path));

    for (size_t i = 0; i < ed->tab_count; i++) {
        if (strcmp(ed->tabs[i].path, abs_path) == 0) {
            ed->active_tab = (int)i;
            ed->focus = FOCUS_EDITOR;
            return true;
        }
    }

    size_t len = 0;
    char *content = cm_read_file(abs_path, &len);
    if (!content) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Cannot open: %s",
                 cm_path_basename(abs_path));
        return false;
    }
    (void)len;

    ed->tabs = (CMTab *)realloc(ed->tabs, (ed->tab_count + 1) * sizeof(CMTab));
    CMTab *tab = &ed->tabs[ed->tab_count++];
    memset(tab, 0, sizeof(*tab));
    cm_strcopy(tab->path, sizeof(tab->path), abs_path);
    cm_strcopy(tab->name, sizeof(tab->name), cm_path_basename(abs_path));
    tab_load_string(tab, content);
    free(content);

    ed->active_tab = (int)(ed->tab_count - 1);
    ed->focus = FOCUS_EDITOR;
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Opened %s", tab->name);
    return true;
}

void cm_ed_close_tab(CMEditorState *ed, int idx) {
    if (!ed || idx < 0 || (size_t)idx >= ed->tab_count) return;
    tab_free(&ed->tabs[idx]);
    for (size_t i = (size_t)idx; i + 1 < ed->tab_count; i++) {
        ed->tabs[i] = ed->tabs[i + 1];
    }
    ed->tab_count--;
    if (ed->tab_count == 0) {
        free(ed->tabs);
        ed->tabs = NULL;
        ed->active_tab = -1;
    } else if (ed->active_tab >= (int)ed->tab_count) {
        ed->active_tab = (int)ed->tab_count - 1;
    }
}

bool cm_ed_save_active(CMEditorState *ed) {
    CMTab *tab = cm_ed_active_tab(ed);
    if (!tab) return false;
    size_t len = 0;
    char *text = cm_ed_tab_to_string(tab, &len);
    bool ok = cm_write_file(tab->path, text, len);
    free(text);
    if (ok) {
        tab->modified = false;
        cm_ed_recompile(ed);
        snprintf(ed->status_msg, sizeof(ed->status_msg),
                 "Saved %s · reloaded in %.1fms", tab->name, ed->last_reload_ms);
    } else {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Error saving %s", tab->name);
    }
    return ok;
}

void cm_ed_init(CMEditorState *ed, const char *start_path) {
    memset(ed, 0, sizeof(*ed));
    ed->active_tab    = -1;
    ed->show_explorer = true;
    ed->show_preview  = true;
    ed->focus         = FOCUS_EXPLORER;
    ed->frame         = 114; /* 1.90s @ 60fps matching proposal concept */
    ed->fps           = 60;
    ed->duration      = 6.0;
    ed->total_frames  = 360;

    char abs_start[CM_MAX_PATH];
    cm_abspath(start_path ? start_path : ".", abs_start, sizeof(abs_start));

    char initial_file[CM_MAX_PATH] = {0};
    if (cm_is_dir(abs_start)) {
        cm_strcopy(ed->root_dir, sizeof(ed->root_dir), abs_start);
        char main_cm[CM_MAX_PATH];
        cm_path_join(main_cm, sizeof(main_cm), abs_start, "main.cm");
        if (cm_file_exists(main_cm)) cm_strcopy(initial_file, sizeof(initial_file), main_cm);
    } else {
        cm_path_dirname(ed->root_dir, sizeof(ed->root_dir), abs_start);
        cm_strcopy(initial_file, sizeof(initial_file), abs_start);
    }

    cm_ftree_init(&ed->tree, ed->root_dir);
    cm_ed_recompile(ed);

    if (initial_file[0]) {
        cm_ed_open_file(ed, initial_file);
        /* Select it in tree */
        for (size_t i = 0; i < ed->tree.count; i++) {
            if (strcmp(ed->tree.items[i]->path, initial_file) == 0) {
                ed->tree_sel = i;
                break;
            }
        }
    } else {
        /* Open first .cm file if any */
        for (size_t i = 0; i < ed->tree.count; i++) {
            CMFileNode *n = ed->tree.items[i];
            if (!n->is_dir && cm_ends_with(n->name, ".cm")) {
                cm_ed_open_file(ed, n->path);
                ed->tree_sel = i;
                break;
            }
        }
    }

    ed->focus = FOCUS_EXPLORER;
    snprintf(ed->status_msg, sizeof(ed->status_msg),
             "Tab: focus · Ctrl+S: save & reload · n/N/r/d: manage files · Space: play");
}

void cm_ed_free(CMEditorState *ed) {
    if (!ed) return;
    for (size_t i = 0; i < ed->tab_count; i++) tab_free(&ed->tabs[i]);
    free(ed->tabs);
    cm_ftree_free(&ed->tree);
    cm_project_free(ed->project);
    memset(ed, 0, sizeof(*ed));
}

void cm_ed_insert_char(CMEditorState *ed, char ch) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    CMTextLine *ln = &t->lines[t->cur_row];
    line_reserve(ln, ln->len + 1);
    memmove(ln->data + t->cur_col + 1, ln->data + t->cur_col, ln->len - (size_t)t->cur_col + 1);
    ln->data[t->cur_col] = ch;
    ln->len++;
    t->cur_col++;
    t->modified = true;
}

void cm_ed_insert_newline(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    CMTextLine *ln = &t->lines[t->cur_row];

    /* Preserve leading indentation */
    size_t indent = 0;
    while (indent < (size_t)t->cur_col && indent < ln->len && ln->data[indent] == ' ') indent++;

    size_t tail_len = ln->len - (size_t)t->cur_col;
    char *tail = cm_strndup(ln->data + t->cur_col, tail_len);
    ln->len = (size_t)t->cur_col;
    ln->data[ln->len] = '\0';

    t->lines = (CMTextLine *)realloc(t->lines, (t->line_count + 1) * sizeof(CMTextLine));
    memmove(&t->lines[t->cur_row + 2], &t->lines[t->cur_row + 1],
            (t->line_count - (size_t)t->cur_row - 1) * sizeof(CMTextLine));
    t->line_count++;

    CMTextLine *next = &t->lines[t->cur_row + 1];
    line_init(next, "", 0);
    line_reserve(next, indent + tail_len);
    for (size_t i = 0; i < indent; i++) next->data[i] = ' ';
    memcpy(next->data + indent, tail, tail_len);
    next->len = indent + tail_len;
    next->data[next->len] = '\0';
    free(tail);

    t->cur_row++;
    t->cur_col  = (int)indent;
    t->modified = true;
}

void cm_ed_backspace(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    if (t->cur_col > 0) {
        CMTextLine *ln = &t->lines[t->cur_row];
        memmove(ln->data + t->cur_col - 1, ln->data + t->cur_col,
                ln->len - (size_t)t->cur_col + 1);
        ln->len--;
        t->cur_col--;
        t->modified = true;
    } else if (t->cur_row > 0) {
        CMTextLine *prev = &t->lines[t->cur_row - 1];
        CMTextLine *cur  = &t->lines[t->cur_row];
        int join_col = (int)prev->len;
        line_reserve(prev, prev->len + cur->len);
        memcpy(prev->data + prev->len, cur->data, cur->len + 1);
        prev->len += cur->len;
        line_free(cur);
        memmove(&t->lines[t->cur_row], &t->lines[t->cur_row + 1],
                (t->line_count - (size_t)t->cur_row - 1) * sizeof(CMTextLine));
        t->line_count--;
        t->cur_row--;
        t->cur_col  = join_col;
        t->modified = true;
    }
}

void cm_ed_delete_char(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    CMTextLine *ln = &t->lines[t->cur_row];
    if ((size_t)t->cur_col < ln->len) {
        memmove(ln->data + t->cur_col, ln->data + t->cur_col + 1,
                ln->len - (size_t)t->cur_col);
        ln->len--;
        t->modified = true;
    } else if ((size_t)t->cur_row + 1 < t->line_count) {
        CMTextLine *next = &t->lines[t->cur_row + 1];
        line_reserve(ln, ln->len + next->len);
        memcpy(ln->data + ln->len, next->data, next->len + 1);
        ln->len += next->len;
        line_free(next);
        memmove(&t->lines[t->cur_row + 1], &t->lines[t->cur_row + 2],
                (t->line_count - (size_t)t->cur_row - 2) * sizeof(CMTextLine));
        t->line_count--;
        t->modified = true;
    }
}

void cm_ed_move_cursor(CMEditorState *ed, int dr, int dc) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    t->cur_row += dr;
    if (t->cur_row < 0) t->cur_row = 0;
    if ((size_t)t->cur_row >= t->line_count) t->cur_row = (int)t->line_count - 1;

    t->cur_col += dc;
    if (t->cur_col < 0) {
        if (t->cur_row > 0) {
            t->cur_row--;
            t->cur_col = (int)t->lines[t->cur_row].len;
        } else {
            t->cur_col = 0;
        }
    } else if ((size_t)t->cur_col > t->lines[t->cur_row].len) {
        if (dc > 0 && (size_t)t->cur_row + 1 < t->line_count) {
            t->cur_row++;
            t->cur_col = 0;
        } else {
            t->cur_col = (int)t->lines[t->cur_row].len;
        }
    }
}

void cm_ed_move_home(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (t) t->cur_col = 0;
}

void cm_ed_move_end(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (t) t->cur_col = (int)t->lines[t->cur_row].len;
}

void cm_ed_ensure_visible(CMEditorState *ed, int view_rows, int view_cols) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    if (view_rows < 1) view_rows = 1;
    if (view_cols < 1) view_cols = 1;
    if (t->cur_row < t->scroll_y) t->scroll_y = t->cur_row;
    if (t->cur_row >= t->scroll_y + view_rows) t->scroll_y = t->cur_row - view_rows + 1;
    if (t->cur_col < t->scroll_x) t->scroll_x = t->cur_col;
    if (t->cur_col >= t->scroll_x + view_cols) t->scroll_x = t->cur_col - view_cols + 1;
}

void cm_ed_begin_new_file(CMEditorState *ed) {
    ed->modal = MODAL_NEW_FILE;
    cm_strcopy(ed->modal_target, sizeof(ed->modal_target),
               cm_ftree_target_dir(&ed->tree, ed->tree_sel));
    snprintf(ed->modal_prompt, sizeof(ed->modal_prompt), "New file in %s/: ",
             cm_path_basename(ed->modal_target));
    ed->modal_input[0] = '\0';
}

void cm_ed_begin_new_folder(CMEditorState *ed) {
    ed->modal = MODAL_NEW_FOLDER;
    cm_strcopy(ed->modal_target, sizeof(ed->modal_target),
               cm_ftree_target_dir(&ed->tree, ed->tree_sel));
    snprintf(ed->modal_prompt, sizeof(ed->modal_prompt), "New folder in %s/: ",
             cm_path_basename(ed->modal_target));
    ed->modal_input[0] = '\0';
}

void cm_ed_begin_rename(CMEditorState *ed) {
    CMFileNode *n = cm_ftree_get(&ed->tree, ed->tree_sel);
    if (!n || n->depth == 0) return;
    ed->modal = MODAL_RENAME;
    cm_strcopy(ed->modal_target, sizeof(ed->modal_target), n->path);
    snprintf(ed->modal_prompt, sizeof(ed->modal_prompt), "Rename '%s' to: ", n->name);
    cm_strcopy(ed->modal_input, sizeof(ed->modal_input), n->name);
}

void cm_ed_begin_delete(CMEditorState *ed) {
    CMFileNode *n = cm_ftree_get(&ed->tree, ed->tree_sel);
    if (!n || n->depth == 0) return;
    ed->modal = MODAL_DELETE_CONFIRM;
    cm_strcopy(ed->modal_target, sizeof(ed->modal_target), n->path);
    snprintf(ed->modal_prompt, sizeof(ed->modal_prompt),
             "Delete '%s'? (y/n): ", n->name);
    ed->modal_input[0] = '\0';
}

void cm_ed_modal_cancel(CMEditorState *ed) {
    ed->modal = MODAL_NONE;
    ed->modal_input[0] = '\0';
}

void cm_ed_modal_submit(CMEditorState *ed) {
    char target[CM_MAX_PATH];
    if (ed->modal == MODAL_NEW_FILE && ed->modal_input[0]) {
        cm_path_join(target, sizeof(target), ed->modal_target, ed->modal_input);
        char parent[CM_MAX_PATH];
        cm_path_dirname(parent, sizeof(parent), target);
        cm_mkdir_p(parent);
        if (!cm_file_exists(target)) {
            const char *starter = cm_ends_with(target, ".cm")
                ? "// New ClawMotion module\n"
                : "";
            cm_write_file(target, starter, strlen(starter));
        }
        cm_ftree_refresh(&ed->tree);
        cm_ed_open_file(ed, target);
        for (size_t i = 0; i < ed->tree.count; i++) {
            if (strcmp(ed->tree.items[i]->path, target) == 0) {
                ed->tree_sel = i;
                break;
            }
        }
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Created %s", ed->modal_input);
    } else if (ed->modal == MODAL_NEW_FOLDER && ed->modal_input[0]) {
        cm_path_join(target, sizeof(target), ed->modal_target, ed->modal_input);
        if (cm_mkdir_p(target)) {
            cm_ftree_refresh(&ed->tree);
            snprintf(ed->status_msg, sizeof(ed->status_msg), "Created folder %s", ed->modal_input);
        } else {
            snprintf(ed->status_msg, sizeof(ed->status_msg), "Failed to create folder");
        }
    } else if (ed->modal == MODAL_RENAME && ed->modal_input[0]) {
        char parent[CM_MAX_PATH];
        cm_path_dirname(parent, sizeof(parent), ed->modal_target);
        cm_path_join(target, sizeof(target), parent, ed->modal_input);
        if (cm_rename_path(ed->modal_target, target)) {
            for (size_t i = 0; i < ed->tab_count; i++) {
                if (strcmp(ed->tabs[i].path, ed->modal_target) == 0) {
                    cm_strcopy(ed->tabs[i].path, sizeof(ed->tabs[i].path), target);
                    cm_strcopy(ed->tabs[i].name, sizeof(ed->tabs[i].name), cm_path_basename(target));
                }
            }
            cm_ftree_refresh(&ed->tree);
            cm_ed_recompile(ed);
            snprintf(ed->status_msg, sizeof(ed->status_msg), "Renamed to %s", ed->modal_input);
        } else {
            snprintf(ed->status_msg, sizeof(ed->status_msg), "Rename failed");
        }
    } else if (ed->modal == MODAL_DELETE_CONFIRM) {
        if (ed->modal_input[0] == 'y' || ed->modal_input[0] == 'Y') {
            if (cm_remove_recursive(ed->modal_target)) {
                for (int i = (int)ed->tab_count - 1; i >= 0; i--) {
                    if (strcmp(ed->tabs[i].path, ed->modal_target) == 0) {
                        cm_ed_close_tab(ed, i);
                    }
                }
                cm_ftree_refresh(&ed->tree);
                if (ed->tree_sel >= ed->tree.count && ed->tree.count > 0) {
                    ed->tree_sel = ed->tree.count - 1;
                }
                cm_ed_recompile(ed);
                snprintf(ed->status_msg, sizeof(ed->status_msg), "Deleted %s",
                         cm_path_basename(ed->modal_target));
            } else {
                snprintf(ed->status_msg, sizeof(ed->status_msg), "Delete failed");
            }
        }
    }
    ed->modal = MODAL_NONE;
    ed->modal_input[0] = '\0';
}

void cm_ed_set_frame(CMEditorState *ed, int frame) {
    if (frame < 0) frame = 0;
    if (frame > ed->total_frames) frame = ed->total_frames;
    ed->frame = frame;
}

void cm_ed_step_frame(CMEditorState *ed, int delta) {
    int nf = ed->frame + delta;
    if (nf < 0) nf = 0;
    if (nf > ed->total_frames) nf = ed->total_frames;
    ed->frame = nf;
}

void cm_ed_tick_playback(CMEditorState *ed) {
    if (!ed->playing) return;
    double now = cm_now_ms();
    if (ed->last_play_ms <= 0.0) {
        ed->last_play_ms = now;
        return;
    }
    double dt = (now - ed->last_play_ms) / 1000.0;
    ed->last_play_ms = now;
    ed->play_accum_sec += dt;
    double frame_dur = 1.0 / (double)(ed->fps > 0 ? ed->fps : 60);
    while (ed->play_accum_sec >= frame_dur) {
        ed->play_accum_sec -= frame_dur;
        ed->frame++;
        if (ed->frame > ed->total_frames) ed->frame = 0;
    }
}

static bool is_kw(const char *s, size_t n) {
    static const char *kws[] = {
        "import", "from", "export", "const", "output", "comp",
        "duration", "track", "at", "transition", "layer", "true", "false"
    };
    for (size_t i = 0; i < sizeof(kws) / sizeof(kws[0]); i++) {
        if (strlen(kws[i]) == n && memcmp(s, kws[i], n) == 0) return true;
    }
    return false;
}

static bool is_type_or_fn(const char *s, size_t n) {
    static const char *fns[] = {
        "Text", "Rect", "Circle", "TitleCard", "Main",
        "ease_out", "ease_in", "ease_in_out", "cubic", "linear",
        "crossfade", "font", "string", "color"
    };
    for (size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); i++) {
        if (strlen(fns[i]) == n && memcmp(s, fns[i], n) == 0) return true;
    }
    return false;
}

void cm_ed_tokenize_line(const char *line, size_t len, CMHighlightKind *out_hl) {
    for (size_t i = 0; i < len; i++) out_hl[i] = HL_DEFAULT;
    size_t i = 0;
    while (i < len) {
        if (line[i] == '/' && i + 1 < len && line[i + 1] == '/') {
            for (; i < len; i++) out_hl[i] = HL_COMMENT;
            break;
        }
        if (line[i] == '"') {
            out_hl[i++] = HL_STRING;
            while (i < len && line[i] != '"') {
                if (line[i] == '\\' && i + 1 < len) out_hl[i++] = HL_STRING;
                out_hl[i++] = HL_STRING;
            }
            if (i < len) out_hl[i++] = HL_STRING;
            continue;
        }
        if (line[i] == '#') {
            size_t st = i++;
            while (i < len && isxdigit((unsigned char)line[i])) i++;
            for (size_t k = st; k < i; k++) out_hl[k] = HL_COLOR_LIT;
            continue;
        }
        if (isdigit((unsigned char)line[i])) {
            size_t st = i;
            while (i < len && (isalnum((unsigned char)line[i]) || line[i] == '.' || line[i] == '%')) i++;
            for (size_t k = st; k < i; k++) out_hl[k] = HL_NUMBER;
            continue;
        }
        if (isalpha((unsigned char)line[i]) || line[i] == '_') {
            size_t st = i;
            while (i < len && (isalnum((unsigned char)line[i]) || line[i] == '_')) i++;
            size_t wlen = i - st;
            CMHighlightKind hk = HL_IDENT;
            if (is_kw(line + st, wlen)) hk = HL_KEYWORD;
            else if (is_type_or_fn(line + st, wlen)) hk = HL_TYPE;
            for (size_t k = st; k < i; k++) out_hl[k] = hk;
            continue;
        }
        if (strchr("{}()[],:=->.+*/;", line[i])) {
            out_hl[i++] = HL_PUNCT;
            continue;
        }
        i++;
    }
}
