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

static void undo_clear_arr(CMUndoEntry **arr, size_t *count, size_t *cap) {
    for (size_t i = 0; i < *count; i++) free((*arr)[i].text);
    free(*arr);
    *arr   = NULL;
    *count = 0;
    *cap   = 0;
}

static void tab_free(CMTab *tab) {
    for (size_t i = 0; i < tab->line_count; i++) line_free(&tab->lines[i]);
    free(tab->lines);
    tab->lines      = NULL;
    tab->line_count = 0;
    undo_clear_arr(&tab->undo, &tab->undo_count, &tab->undo_cap);
    undo_clear_arr(&tab->redo, &tab->redo_count, &tab->redo_cap);
}

static void tab_load_string(CMTab *tab, const char *text) {
    for (size_t i = 0; i < tab->line_count; i++) line_free(&tab->lines[i]);
    free(tab->lines);
    tab->lines      = NULL;
    tab->line_count = 0;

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

CMFileKind cm_ed_classify_file(const CMFileNode *node) {
    if (!node) return CM_FKIND_GENERIC;
    if (node->is_dir) return CM_FKIND_DIR;
    const char *n = node->name;
    if (cm_ends_with(n, ".cm")) return CM_FKIND_CM;
    if (cm_ends_with(n, ".c") || cm_ends_with(n, ".h") ||
        cm_ends_with(n, ".cpp") || cm_ends_with(n, ".js") ||
        cm_ends_with(n, ".ts") || cm_ends_with(n, ".py") ||
        cm_ends_with(n, ".json") || cm_ends_with(n, ".sh")) {
        return CM_FKIND_CODE;
    }
    if (cm_ends_with(n, ".png") || cm_ends_with(n, ".jpg") ||
        cm_ends_with(n, ".jpeg") || cm_ends_with(n, ".bmp") ||
        cm_ends_with(n, ".ppm") || cm_ends_with(n, ".svg") ||
        cm_ends_with(n, ".webp")) {
        return CM_FKIND_IMAGE;
    }
    if (cm_ends_with(n, ".mp4") || cm_ends_with(n, ".mov") ||
        cm_ends_with(n, ".webm") || cm_ends_with(n, ".wav") ||
        cm_ends_with(n, ".mp3") || cm_ends_with(n, ".ogg")) {
        return CM_FKIND_MEDIA;
    }
    if (cm_ends_with(n, ".md") || cm_ends_with(n, ".txt")) {
        return CM_FKIND_DOC;
    }
    return CM_FKIND_GENERIC;
}

static void mark_dirty(CMEditorState *ed, CMTab *t) {
    if (!t) return;
    t->modified = (t->cur_rev_id != t->saved_rev_id);
    if (cm_ends_with(t->path, ".cm")) {
        ed->dirty_compile = true;
        ed->last_edit_ms  = cm_now_ms();
    }
}

/* ---- Undo / Redo ---- */
static void push_entry(CMUndoEntry **arr, size_t *count, size_t *cap, const CMTab *t) {
    const size_t MAX_UNDO = 128;
    if (*count >= MAX_UNDO) {
        free((*arr)[0].text);
        memmove(&(*arr)[0], &(*arr)[1], (*count - 1) * sizeof(CMUndoEntry));
        (*count)--;
    }
    if (*count >= *cap) {
        size_t nc = *cap ? *cap * 2 : 32;
        *arr = (CMUndoEntry *)realloc(*arr, nc * sizeof(CMUndoEntry));
        *cap = nc;
    }
    CMUndoEntry *e = &(*arr)[(*count)++];
    e->text    = cm_ed_tab_to_string(t, &e->len);
    e->cur_row = t->cur_row;
    e->cur_col = t->cur_col;
    e->has_sel = t->has_sel;
    e->sel_row = t->sel_row;
    e->sel_col = t->sel_col;
    e->rev_id  = t->cur_rev_id;
}

static void tab_record_undo(CMTab *t, CMUndoAct act, bool force_new) {
    double now = cm_now_ms();
    bool coalesce = (!force_new &&
                     act == t->last_undo_act &&
                     (act == UNDO_ACT_TYPE || act == UNDO_ACT_DELETE) &&
                     (now - t->last_undo_ms) < 550.0 &&
                     t->undo_count > 0);
    if (!coalesce) {
        push_entry(&t->undo, &t->undo_count, &t->undo_cap, t);
    }
    undo_clear_arr(&t->redo, &t->redo_count, &t->redo_cap);
    t->cur_rev_id    = ++t->next_rev_id;
    t->last_undo_act = act;
    t->last_undo_ms  = now;
}

bool cm_ed_undo(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t || t->undo_count == 0) return false;
    push_entry(&t->redo, &t->redo_count, &t->redo_cap, t);

    CMUndoEntry e = t->undo[--t->undo_count];
    tab_load_string(t, e.text);
    free(e.text);
    t->cur_row = e.cur_row;
    t->cur_col = e.cur_col;
    t->has_sel = e.has_sel;
    t->sel_row = e.sel_row;
    t->sel_col = e.sel_col;
    t->cur_rev_id = e.rev_id;
    t->last_undo_act = UNDO_ACT_NONE;
    if (t->cur_row >= (int)t->line_count) t->cur_row = (int)t->line_count - 1;
    if (t->cur_row < 0) t->cur_row = 0;
    if (t->cur_col > (int)t->lines[t->cur_row].len) t->cur_col = (int)t->lines[t->cur_row].len;
    mark_dirty(ed, t);
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Undo");
    return true;
}

bool cm_ed_redo(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t || t->redo_count == 0) return false;
    push_entry(&t->undo, &t->undo_count, &t->undo_cap, t);

    CMUndoEntry e = t->redo[--t->redo_count];
    tab_load_string(t, e.text);
    free(e.text);
    t->cur_row = e.cur_row;
    t->cur_col = e.cur_col;
    t->has_sel = e.has_sel;
    t->sel_row = e.sel_row;
    t->sel_col = e.sel_col;
    t->cur_rev_id = e.rev_id;
    t->last_undo_act = UNDO_ACT_NONE;
    if (t->cur_row >= (int)t->line_count) t->cur_row = (int)t->line_count - 1;
    if (t->cur_row < 0) t->cur_row = 0;
    if (t->cur_col > (int)t->lines[t->cur_row].len) t->cur_col = (int)t->lines[t->cur_row].len;
    mark_dirty(ed, t);
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Redo");
    return true;
}

/* ---- Selection Helpers ---- */
bool cm_ed_get_selection(const CMTab *t, int *r0, int *c0, int *r1, int *c1) {
    if (!t || !t->has_sel) return false;
    if (t->sel_row == t->cur_row && t->sel_col == t->cur_col) return false;
    if (t->sel_row < t->cur_row || (t->sel_row == t->cur_row && t->sel_col < t->cur_col)) {
        if (r0) *r0 = t->sel_row;
        if (c0) *c0 = t->sel_col;
        if (r1) *r1 = t->cur_row;
        if (c1) *c1 = t->cur_col;
    } else {
        if (r0) *r0 = t->cur_row;
        if (c0) *c0 = t->cur_col;
        if (r1) *r1 = t->sel_row;
        if (c1) *c1 = t->sel_col;
    }
    return true;
}

void cm_ed_clear_selection(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (t) t->has_sel = false;
}

void cm_ed_select_all(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t || t->line_count == 0) return;
    t->sel_row = 0;
    t->sel_col = 0;
    t->cur_row = (int)t->line_count - 1;
    t->cur_col = (int)t->lines[t->cur_row].len;
    t->has_sel = (t->cur_row != 0 || t->cur_col != 0);
}

static bool is_word_ch(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

void cm_ed_select_word_at(CMEditorState *ed, int row, int col) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t || t->line_count == 0) return;
    if (row < 0) row = 0;
    if (row >= (int)t->line_count) row = (int)t->line_count - 1;
    const CMTextLine *ln = &t->lines[row];
    if (col < 0) col = 0;
    if (col > (int)ln->len) col = (int)ln->len;
    if (ln->len == 0) {
        t->cur_row = row;
        t->cur_col = 0;
        t->has_sel = false;
        return;
    }
    int probe = col;
    if (probe >= (int)ln->len) probe = (int)ln->len - 1;
    if (!is_word_ch(ln->data[probe]) && probe > 0 && is_word_ch(ln->data[probe - 1])) {
        probe--;
    }
    int a = probe, b = probe;
    if (is_word_ch(ln->data[probe])) {
        while (a > 0 && is_word_ch(ln->data[a - 1])) a--;
        while (b < (int)ln->len && is_word_ch(ln->data[b])) b++;
    } else {
        while (a > 0 && !is_word_ch(ln->data[a - 1]) && ln->data[a - 1] != ' ') a--;
        while (b < (int)ln->len && !is_word_ch(ln->data[b]) && ln->data[b] != ' ') b++;
    }
    t->sel_row = row;
    t->sel_col = a;
    t->cur_row = row;
    t->cur_col = b;
    t->has_sel = (b > a);
}

void cm_ed_select_line(CMEditorState *ed, int row) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t || t->line_count == 0) return;
    if (row < 0) row = 0;
    if (row >= (int)t->line_count) row = (int)t->line_count - 1;
    t->sel_row = row;
    t->sel_col = 0;
    if ((size_t)row + 1 < t->line_count) {
        t->cur_row = row + 1;
        t->cur_col = 0;
    } else {
        t->cur_row = row;
        t->cur_col = (int)t->lines[row].len;
    }
    t->has_sel = (t->sel_row != t->cur_row || t->sel_col != t->cur_col);
}

char *cm_ed_get_selected_text(const CMEditorState *ed) {
    if (!ed || ed->active_tab < 0 || (size_t)ed->active_tab >= ed->tab_count) return NULL;
    const CMTab *t = &ed->tabs[ed->active_tab];
    int r0, c0, r1, c1;
    if (!cm_ed_get_selection(t, &r0, &c0, &r1, &c1)) return NULL;
    StrBuf sb;
    sb_init(&sb);
    if (r0 == r1) {
        sb_append_len(&sb, t->lines[r0].data + c0, (size_t)(c1 - c0));
    } else {
        sb_append_len(&sb, t->lines[r0].data + c0, t->lines[r0].len - (size_t)c0);
        sb_append_char(&sb, '\n');
        for (int r = r0 + 1; r < r1; r++) {
            sb_append_len(&sb, t->lines[r].data, t->lines[r].len);
            sb_append_char(&sb, '\n');
        }
        sb_append_len(&sb, t->lines[r1].data, (size_t)c1);
    }
    return sb.data ? sb.data : cm_strdup("");
}

static bool delete_selection_internal(CMTab *t) {
    int r0, c0, r1, c1;
    if (!cm_ed_get_selection(t, &r0, &c0, &r1, &c1)) {
        t->has_sel = false;
        return false;
    }
    if (r0 == r1) {
        CMTextLine *ln = &t->lines[r0];
        memmove(ln->data + c0, ln->data + c1, ln->len - (size_t)c1 + 1);
        ln->len -= (size_t)(c1 - c0);
    } else {
        CMTextLine *first = &t->lines[r0];
        CMTextLine *last  = &t->lines[r1];
        size_t tail_len = last->len - (size_t)c1;
        line_reserve(first, (size_t)c0 + tail_len);
        memcpy(first->data + c0, last->data + c1, tail_len + 1);
        first->len = (size_t)c0 + tail_len;
        for (int r = r0 + 1; r <= r1; r++) line_free(&t->lines[r]);
        int removed = r1 - r0;
        memmove(&t->lines[r0 + 1], &t->lines[r1 + 1],
                (t->line_count - (size_t)r1 - 1) * sizeof(CMTextLine));
        t->line_count -= (size_t)removed;
    }
    t->cur_row = r0;
    t->cur_col = c0;
    t->has_sel = false;
    return true;
}

bool cm_ed_delete_selection(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return false;
    int r0, c0, r1, c1;
    if (!cm_ed_get_selection(t, &r0, &c0, &r1, &c1)) return false;
    tab_record_undo(t, UNDO_ACT_OTHER, true);
    delete_selection_internal(t);
    mark_dirty(ed, t);
    return true;
}

/* ---- Project Recompile & Multi-Line AST Timeline Translation ---- */
static void tl_push(CMEditorState *ed, const CMTimelineItem *item) {
    if (ed->tl_count >= ed->tl_cap) {
        size_t nc = ed->tl_cap ? ed->tl_cap * 2 : 32;
        ed->tl_items = (CMTimelineItem *)realloc(ed->tl_items, nc * sizeof(CMTimelineItem));
        ed->tl_cap = nc;
    }
    ed->tl_items[ed->tl_count++] = *item;
}

bool cm_ed_tl_is_collapsed(const CMEditorState *ed, const char *key) {
    if (!ed || !key || !*key) return false;
    for (size_t i = 0; i < ed->tl_collapsed_count; i++) {
        if (strcmp(ed->tl_collapsed_keys[i], key) == 0) return true;
    }
    return false;
}

void cm_ed_tl_toggle_collapse(CMEditorState *ed, const char *key) {
    if (!ed || !key || !*key) return;
    for (size_t i = 0; i < ed->tl_collapsed_count; i++) {
        if (strcmp(ed->tl_collapsed_keys[i], key) == 0) {
            for (size_t j = i; j + 1 < ed->tl_collapsed_count; j++) {
                memcpy(ed->tl_collapsed_keys[j], ed->tl_collapsed_keys[j + 1], 256);
            }
            ed->tl_collapsed_count--;
            return;
        }
    }
    ed->tl_collapsed_keys = (char (*)[256])realloc(
        ed->tl_collapsed_keys, (ed->tl_collapsed_count + 1) * 256);
    cm_strcopy(ed->tl_collapsed_keys[ed->tl_collapsed_count++], 256, key);
}

bool cm_ed_tl_item_visible(const CMEditorState *ed, size_t idx) {
    if (!ed || idx >= ed->tl_count) return false;
    int p = ed->tl_items[idx].parent_idx;
    while (p >= 0 && (size_t)p < ed->tl_count) {
        if (cm_ed_tl_is_collapsed(ed, ed->tl_items[p].key)) return false;
        p = ed->tl_items[p].parent_idx;
    }
    return true;
}

static CMColor layer_accent_color(const char *kind) {
    if (!kind) return cm_rgba(168, 85, 247, 255);
    if (strcmp(kind, "Text") == 0)   return cm_rgba(96, 165, 250, 255);
    if (strcmp(kind, "Rect") == 0)   return cm_rgba(244, 114, 182, 255);
    if (strcmp(kind, "Circle") == 0) return cm_rgba(52, 211, 153, 255);
    return cm_rgba(168, 85, 247, 255);
}

static void add_layers_to_tl(CMEditorState *ed, const CMComp *comp, const CMModule *mod,
                             double base_start, double base_end,
                             int parent_idx, int depth, const char *prefix) {
    const char *file = (mod && mod->path) ? mod->path : ed->project->entry_file;
    for (size_t l = 0; l < comp->layer_count; l++) {
        const CMLayer *ly = &comp->layers[l];
        CMTimelineItem li;
        memset(&li, 0, sizeof(li));
        li.kind       = TL_ITEM_LAYER;
        li.depth      = depth;
        li.parent_idx = parent_idx;
        li.start_sec  = base_start;
        li.end_sec    = base_end;
        li.color      = layer_accent_color(ly->kind);
        li.color2     = li.color;
        li.line       = ly->line;
        cm_strcopy(li.file, sizeof(li.file), file);
        snprintf(li.key, sizeof(li.key), "%s/L:%s:%zu", prefix, ly->name ? ly->name : "layer", l);
        snprintf(li.label, sizeof(li.label), "%s", ly->name ? ly->name : "layer");
        snprintf(li.detail, sizeof(li.detail), "%s", ly->kind ? ly->kind : "Layer");

        size_t anim_cnt = 0;
        for (size_t p = 0; p < ly->prop_count; p++) {
            if (ly->props[p].animated) anim_cnt++;
        }
        li.has_children = (anim_cnt > 0);
        int layer_idx = (int)ed->tl_count;
        tl_push(ed, &li);
        if (parent_idx >= 0) ed->tl_items[parent_idx].has_children = true;

        for (size_t p = 0; p < ly->prop_count; p++) {
            const CMProp *pr = &ly->props[p];
            if (!pr->animated) continue;
            CMTimelineItem pi;
            memset(&pi, 0, sizeof(pi));
            pi.kind       = TL_ITEM_PROP;
            pi.depth      = depth + 1;
            pi.parent_idx = layer_idx;
            pi.start_sec  = base_start;
            double dur    = pr->dur > 0.001 ? pr->dur : 0.5;
            pi.end_sec    = base_start + dur;
            if (pi.end_sec > base_end) pi.end_sec = base_end;
            pi.color      = cm_rgba(251, 146, 60, 255);
            pi.color2     = cm_rgba(244, 63, 94, 255);
            pi.line       = pr->line;
            cm_strcopy(pi.file, sizeof(pi.file), file);
            cm_strcopy(pi.easing, sizeof(pi.easing), pr->easing ? pr->easing : "linear");
            snprintf(pi.key, sizeof(pi.key), "%.140s/P:%.40s:%zu", li.key, pr->key ? pr->key : "prop", p);
            snprintf(pi.label, sizeof(pi.label), "%s", pr->key ? pr->key : "prop");
            snprintf(pi.detail, sizeof(pi.detail), "%s(%.2fs)", pi.easing, dur);
            tl_push(ed, &pi);
        }
    }
}

void cm_ed_rebuild_timeline(CMEditorState *ed) {
    if (!ed) return;
    ed->tl_count = 0;
    if (!ed->project || !ed->project->main_comp) return;
    const CMComp *main_comp = ed->project->main_comp;
    const char *main_file   = ed->project->main_module
        ? ed->project->main_module->path : ed->project->entry_file;

    /* Direct layers on Main() if any */
    if (main_comp->layer_count > 0) {
        add_layers_to_tl(ed, main_comp, ed->project->main_module,
                         0.0, ed->duration, -1, 0, "Main");
    }

    /* Track palette */
    static const CMColor track_colors[4][2] = {
        { { 239, 68, 68, 255 },  { 168, 85, 247, 255 } },
        { { 168, 85, 247, 255 }, { 59, 130, 246, 255 } },
        { { 16, 185, 129, 255 }, { 56, 189, 248, 255 } },
        { { 245, 158, 11, 255 }, { 239, 68, 68, 255 } }
    };

    for (size_t t = 0; t < main_comp->track_count; t++) {
        const CMTrack *tr = &main_comp->tracks[t];
        double tr_start = 1e9, tr_end = 0.0;
        for (size_t c = 0; c < tr->clip_count; c++) {
            if (tr->clips[c].start < tr_start) tr_start = tr->clips[c].start;
            if (tr->clips[c].end > tr_end)     tr_end   = tr->clips[c].end;
        }
        if (tr->clip_count == 0) {
            tr_start = 0.0;
            tr_end = ed->duration;
        }

        CMTimelineItem ti;
        memset(&ti, 0, sizeof(ti));
        ti.kind         = TL_ITEM_TRACK;
        ti.depth        = 0;
        ti.parent_idx   = -1;
        ti.has_children = (tr->clip_count > 0);
        ti.start_sec    = tr_start;
        ti.end_sec      = tr_end;
        ti.color        = track_colors[t % 4][0];
        ti.color2       = track_colors[t % 4][1];
        ti.line         = tr->line;
        cm_strcopy(ti.file, sizeof(ti.file), main_file);
        snprintf(ti.key, sizeof(ti.key), "T:%s:%zu", tr->name ? tr->name : "track", t);
        snprintf(ti.label, sizeof(ti.label), "%s", tr->name ? tr->name : "track");
        snprintf(ti.detail, sizeof(ti.detail), "%zu clip%s",
                 tr->clip_count, tr->clip_count == 1 ? "" : "s");
        int track_idx = (int)ed->tl_count;
        tl_push(ed, &ti);

        for (size_t c = 0; c < tr->clip_count; c++) {
            const CMClip *cl = &tr->clips[c];
            CMTimelineItem ci;
            memset(&ci, 0, sizeof(ci));
            ci.kind       = TL_ITEM_CLIP;
            ci.depth      = 1;
            ci.parent_idx = track_idx;
            ci.start_sec  = cl->start;
            ci.end_sec    = cl->end > cl->start ? cl->end : cl->start + 0.2;
            ci.has_trans  = cl->has_transition;
            ci.trans_dur  = cl->trans_dur;
            cm_strcopy(ci.trans_name, sizeof(ci.trans_name),
                       cl->trans_name ? cl->trans_name : "");
            ci.color  = track_colors[(t + c) % 4][0];
            ci.color2 = track_colors[(t + c) % 4][1];
            ci.line   = cl->line;
            cm_strcopy(ci.file, sizeof(ci.file), main_file);

            const char *arg_preview = "";
            if (cl->arg_count > 0 && cl->args[0] &&
                cl->args[0]->kind == EXPR_STRING && cl->args[0]->str) {
                arg_preview = cl->args[0]->str;
            }
            snprintf(ci.key, sizeof(ci.key), "%.140s/C:%.40s:%zu", ti.key,
                     cl->comp_name ? cl->comp_name : "clip", c);
            snprintf(ci.label, sizeof(ci.label), "%s",
                     cl->comp_name ? cl->comp_name : "Clip");
            if (arg_preview[0]) {
                snprintf(ci.detail, sizeof(ci.detail), "\"%s\"", arg_preview);
            } else if (cl->has_transition) {
                snprintf(ci.detail, sizeof(ci.detail), "%s(%.2fs)",
                         ci.trans_name, ci.trans_dur);
            }

            /* Resolve accent color if passed as 2nd arg */
            if (cl->arg_count > 1 && cl->args[1]) {
                ci.color = cm_project_resolve_color(ed->project, cl->args[1], ci.color);
            }

            const CMModule *sub_mod = NULL;
            const CMComp *sub = cm_project_find_comp_with_module(ed->project, cl->comp_name, &sub_mod);
            ci.has_children = (sub && sub->layer_count > 0);
            int clip_idx = (int)ed->tl_count;
            tl_push(ed, &ci);

            if (sub) {
                add_layers_to_tl(ed, sub, sub_mod, ci.start_sec, ci.end_sec,
                                 clip_idx, 2, ci.key);
            }
        }
    }

    if (ed->tl_selected >= (int)ed->tl_count) {
        ed->tl_selected = ed->tl_count > 0 ? (int)ed->tl_count - 1 : -1;
    }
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
    ed->dirty_compile  = false;
    cm_ed_rebuild_timeline(ed);
}

void cm_ed_tick_recompile(CMEditorState *ed) {
    if (!ed || !ed->dirty_compile) return;
    if (cm_now_ms() - ed->last_edit_ms >= 90.0) {
        cm_ed_recompile(ed);
    }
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
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Opened %.200s", tab->name);
    return true;
}

void cm_ed_jump_to(CMEditorState *ed, const char *path, int line_1based) {
    if (!ed || !path || !*path) return;
    if (!cm_ed_open_file(ed, path)) return;
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    int r = line_1based > 0 ? line_1based - 1 : 0;
    if (r >= (int)t->line_count) r = (int)t->line_count - 1;
    t->cur_row = r;
    t->cur_col = 0;
    t->has_sel = false;
    t->scroll_y = r > 4 ? r - 4 : 0;
    ed->center_view = VIEW_CODE;
    ed->focus = FOCUS_EDITOR;
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Jumped to %s:%d",
             cm_path_basename(path), r + 1);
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
        tab->saved_rev_id = tab->cur_rev_id;
        tab->modified     = false;
        cm_ed_recompile(ed);
        snprintf(ed->status_msg, sizeof(ed->status_msg),
                 "Saved %.120s · reloaded in %.1fms", tab->name, ed->last_reload_ms);
    } else {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Error saving %.200s", tab->name);
    }
    return ok;
}

void cm_ed_init(CMEditorState *ed, const char *start_path) {
    memset(ed, 0, sizeof(*ed));
    ed->active_tab    = -1;
    ed->show_explorer = true;
    ed->show_preview  = true;
    ed->center_view   = VIEW_CODE;
    ed->focus         = FOCUS_EDITOR;
    ed->frame         = 114;
    ed->fps           = 60;
    ed->duration      = 6.0;
    ed->total_frames  = 360;
    ed->tl_selected   = -1;
    ed->tl_zoom       = 130.0;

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
        for (size_t i = 0; i < ed->tree.count; i++) {
            if (strcmp(ed->tree.items[i]->path, initial_file) == 0) {
                ed->tree_sel = i;
                break;
            }
        }
    } else {
        for (size_t i = 0; i < ed->tree.count; i++) {
            CMFileNode *n = ed->tree.items[i];
            if (!n->is_dir && cm_ends_with(n->name, ".cm")) {
                cm_ed_open_file(ed, n->path);
                ed->tree_sel = i;
                break;
            }
        }
    }

    ed->focus = FOCUS_EDITOR;
    snprintf(ed->status_msg, sizeof(ed->status_msg),
             "Ctrl+1/2: Code/Timeline · Ctrl+S: Save · Ctrl+Z/Y: Undo/Redo · Space: Play");
}

void cm_ed_free(CMEditorState *ed) {
    if (!ed) return;
    for (size_t i = 0; i < ed->tab_count; i++) tab_free(&ed->tabs[i]);
    free(ed->tabs);
    free(ed->clipboard);
    free(ed->tl_items);
    free(ed->tl_collapsed_keys);
    cm_ftree_free(&ed->tree);
    cm_project_free(ed->project);
    memset(ed, 0, sizeof(*ed));
}

/* ---- Text Editing ---- */
static void insert_char_raw(CMTab *t, char ch) {
    CMTextLine *ln = &t->lines[t->cur_row];
    line_reserve(ln, ln->len + 1);
    memmove(ln->data + t->cur_col + 1, ln->data + t->cur_col,
            ln->len - (size_t)t->cur_col + 1);
    ln->data[t->cur_col] = ch;
    ln->len++;
    t->cur_col++;
}

static void insert_newline_raw(CMTab *t, bool keep_indent) {
    CMTextLine *ln = &t->lines[t->cur_row];
    size_t indent = 0;
    if (keep_indent) {
        while (indent < (size_t)t->cur_col && indent < ln->len &&
               ln->data[indent] == ' ') indent++;
    }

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
    t->cur_col = (int)indent;
}

void cm_ed_insert_char(CMEditorState *ed, char ch) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    bool had_sel = t->has_sel;
    bool break_word = (ch == ' ' || ch == '\t' || had_sel);
    tab_record_undo(t, UNDO_ACT_TYPE, break_word);
    if (had_sel) delete_selection_internal(t);
    insert_char_raw(t, ch);
    mark_dirty(ed, t);
}

void cm_ed_insert_text(CMEditorState *ed, const char *text) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t || !text || !*text) return;
    tab_record_undo(t, UNDO_ACT_OTHER, true);
    delete_selection_internal(t);
    for (const char *p = text; *p; p++) {
        if (*p == '\r') continue;
        if (*p == '\n') insert_newline_raw(t, false);
        else if (*p == '\t') {
            insert_char_raw(t, ' ');
            insert_char_raw(t, ' ');
        } else if ((unsigned char)*p >= 32 && (unsigned char)*p < 127) {
            insert_char_raw(t, *p);
        }
    }
    mark_dirty(ed, t);
}

void cm_ed_insert_newline(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    tab_record_undo(t, UNDO_ACT_OTHER, true);
    delete_selection_internal(t);
    insert_newline_raw(t, true);
    mark_dirty(ed, t);
}

void cm_ed_indent_selection(CMEditorState *ed, bool outdent) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    int r0, c0, r1, c1;
    bool has = cm_ed_get_selection(t, &r0, &c0, &r1, &c1);
    if (!has && !outdent) {
        tab_record_undo(t, UNDO_ACT_OTHER, true);
        insert_char_raw(t, ' ');
        insert_char_raw(t, ' ');
        mark_dirty(ed, t);
        return;
    }
    if (!has) {
        r0 = r1 = t->cur_row;
    } else if (c1 == 0 && r1 > r0) {
        r1--;
    }

    tab_record_undo(t, UNDO_ACT_OTHER, true);
    for (int r = r0; r <= r1; r++) {
        CMTextLine *ln = &t->lines[r];
        if (!outdent) {
            line_reserve(ln, ln->len + 2);
            memmove(ln->data + 2, ln->data, ln->len + 1);
            ln->data[0] = ' ';
            ln->data[1] = ' ';
            ln->len += 2;
        } else {
            size_t rm = 0;
            while (rm < 2 && rm < ln->len && ln->data[rm] == ' ') rm++;
            if (rm > 0) {
                memmove(ln->data, ln->data + rm, ln->len - rm + 1);
                ln->len -= rm;
            }
        }
    }
    if (has) {
        if (!outdent) {
            if (t->sel_col > 0) t->sel_col += 2;
            if (t->cur_col > 0) t->cur_col += 2;
        } else {
            t->sel_col = t->sel_col > 2 ? t->sel_col - 2 : 0;
            t->cur_col = t->cur_col > 2 ? t->cur_col - 2 : 0;
        }
    } else {
        t->cur_col = t->cur_col > 2 ? t->cur_col - 2 : 0;
    }
    mark_dirty(ed, t);
}

void cm_ed_backspace(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    if (t->has_sel) {
        cm_ed_delete_selection(ed);
        return;
    }
    if (t->cur_col == 0 && t->cur_row == 0) return;
    tab_record_undo(t, UNDO_ACT_DELETE, t->cur_col == 0);
    if (t->cur_col > 0) {
        CMTextLine *ln = &t->lines[t->cur_row];
        memmove(ln->data + t->cur_col - 1, ln->data + t->cur_col,
                ln->len - (size_t)t->cur_col + 1);
        ln->len--;
        t->cur_col--;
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
        t->cur_col = join_col;
    }
    mark_dirty(ed, t);
}

void cm_ed_delete_char(CMEditorState *ed) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    if (t->has_sel) {
        cm_ed_delete_selection(ed);
        return;
    }
    CMTextLine *ln = &t->lines[t->cur_row];
    if ((size_t)t->cur_col >= ln->len && (size_t)t->cur_row + 1 >= t->line_count) return;
    tab_record_undo(t, UNDO_ACT_DELETE, (size_t)t->cur_col >= ln->len);
    if ((size_t)t->cur_col < ln->len) {
        memmove(ln->data + t->cur_col, ln->data + t->cur_col + 1,
                ln->len - (size_t)t->cur_col);
        ln->len--;
    } else if ((size_t)t->cur_row + 1 < t->line_count) {
        CMTextLine *next = &t->lines[t->cur_row + 1];
        line_reserve(ln, ln->len + next->len);
        memcpy(ln->data + ln->len, next->data, next->len + 1);
        ln->len += next->len;
        line_free(next);
        memmove(&t->lines[t->cur_row + 1], &t->lines[t->cur_row + 2],
                (t->line_count - (size_t)t->cur_row - 2) * sizeof(CMTextLine));
        t->line_count--;
    }
    mark_dirty(ed, t);
}

void cm_ed_set_cursor(CMEditorState *ed, int row, int col, bool extend_sel) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t || t->line_count == 0) return;
    if (extend_sel && !t->has_sel) {
        t->sel_row = t->cur_row;
        t->sel_col = t->cur_col;
        t->has_sel = true;
    }
    if (row < 0) row = 0;
    if ((size_t)row >= t->line_count) row = (int)t->line_count - 1;
    if (col < 0) col = 0;
    if ((size_t)col > t->lines[row].len) col = (int)t->lines[row].len;
    t->cur_row = row;
    t->cur_col = col;
    if (!extend_sel) t->has_sel = false;
    else if (t->sel_row == t->cur_row && t->sel_col == t->cur_col) t->has_sel = false;
}

void cm_ed_move_cursor_ext(CMEditorState *ed, int dr, int dc, bool extend_sel) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    if (!extend_sel && t->has_sel && dr == 0 && (dc == -1 || dc == 1)) {
        int r0, c0, r1, c1;
        if (cm_ed_get_selection(t, &r0, &c0, &r1, &c1)) {
            t->cur_row = (dc < 0) ? r0 : r1;
            t->cur_col = (dc < 0) ? c0 : c1;
            t->has_sel = false;
            return;
        }
    }
    if (extend_sel && !t->has_sel) {
        t->sel_row = t->cur_row;
        t->sel_col = t->cur_col;
        t->has_sel = true;
    }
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
    if (!extend_sel) t->has_sel = false;
    else if (t->sel_row == t->cur_row && t->sel_col == t->cur_col) t->has_sel = false;
}

void cm_ed_move_cursor(CMEditorState *ed, int dr, int dc) {
    cm_ed_move_cursor_ext(ed, dr, dc, false);
}

void cm_ed_move_word(CMEditorState *ed, int dir, bool extend_sel) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    if (extend_sel && !t->has_sel) {
        t->sel_row = t->cur_row;
        t->sel_col = t->cur_col;
        t->has_sel = true;
    }
    int r = t->cur_row;
    int c = t->cur_col;
    if (dir < 0) {
        if (c == 0) {
            if (r > 0) {
                r--;
                c = (int)t->lines[r].len;
            }
        } else {
            const CMTextLine *ln = &t->lines[r];
            while (c > 0 && isspace((unsigned char)ln->data[c - 1])) c--;
            if (c > 0 && is_word_ch(ln->data[c - 1])) {
                while (c > 0 && is_word_ch(ln->data[c - 1])) c--;
            } else {
                while (c > 0 && !isspace((unsigned char)ln->data[c - 1]) &&
                       !is_word_ch(ln->data[c - 1])) c--;
            }
        }
    } else {
        const CMTextLine *ln = &t->lines[r];
        if ((size_t)c >= ln->len) {
            if ((size_t)r + 1 < t->line_count) {
                r++;
                c = 0;
            }
        } else {
            if (is_word_ch(ln->data[c])) {
                while ((size_t)c < ln->len && is_word_ch(ln->data[c])) c++;
            } else if (!isspace((unsigned char)ln->data[c])) {
                while ((size_t)c < ln->len && !isspace((unsigned char)ln->data[c]) &&
                       !is_word_ch(ln->data[c])) c++;
            }
            while ((size_t)c < ln->len && isspace((unsigned char)ln->data[c])) c++;
        }
    }
    t->cur_row = r;
    t->cur_col = c;
    if (!extend_sel) t->has_sel = false;
    else if (t->sel_row == t->cur_row && t->sel_col == t->cur_col) t->has_sel = false;
}

void cm_ed_move_home_ext(CMEditorState *ed, bool extend_sel) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    /* Smart home: toggle between first non-whitespace and col 0 */
    const CMTextLine *ln = &t->lines[t->cur_row];
    int indent = 0;
    while ((size_t)indent < ln->len && ln->data[indent] == ' ') indent++;
    int target = (t->cur_col == indent) ? 0 : indent;
    cm_ed_set_cursor(ed, t->cur_row, target, extend_sel);
}

void cm_ed_move_end_ext(CMEditorState *ed, bool extend_sel) {
    CMTab *t = cm_ed_active_tab(ed);
    if (!t) return;
    cm_ed_set_cursor(ed, t->cur_row, (int)t->lines[t->cur_row].len, extend_sel);
}

void cm_ed_move_home(CMEditorState *ed) { cm_ed_move_home_ext(ed, false); }
void cm_ed_move_end(CMEditorState *ed)  { cm_ed_move_end_ext(ed, false); }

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

/* ---- File Manager Modals ---- */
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
    snprintf(ed->modal_prompt, sizeof(ed->modal_prompt), "Rename '%.100s' to: ", n->name);
    cm_strcopy(ed->modal_input, sizeof(ed->modal_input), n->name);
}

void cm_ed_begin_delete(CMEditorState *ed) {
    CMFileNode *n = cm_ftree_get(&ed->tree, ed->tree_sel);
    if (!n || n->depth == 0) return;
    ed->modal = MODAL_DELETE_CONFIRM;
    cm_strcopy(ed->modal_target, sizeof(ed->modal_target), n->path);
    snprintf(ed->modal_prompt, sizeof(ed->modal_prompt),
             "Delete '%.100s'? (y/n): ", n->name);
    ed->modal_input[0] = '\0';
}

void cm_ed_modal_cancel(CMEditorState *ed) {
    ed->modal = MODAL_NONE;
    ed->modal_input[0] = '\0';
}

static bool trim_entry_name(const char *raw, char *out, size_t out_sz, bool allow_slashes) {
    if (!raw || !out || out_sz == 0) return false;
    while (*raw && isspace((unsigned char)*raw)) raw++;
    size_t n = strlen(raw);
    while (n > 0 && isspace((unsigned char)raw[n - 1])) n--;
    if (n == 0 || n >= out_sz) return false;
    memcpy(out, raw, n);
    out[n] = '\0';
    if (strcmp(out, ".") == 0 || strcmp(out, "..") == 0) return false;
    if (strchr(out, '\\') != NULL) return false;
    if (!allow_slashes) {
        if (strchr(out, '/') != NULL) return false;
    } else {
        if (out[0] == '/') return false;
        const char *p = out;
        while (*p) {
            while (*p == '/') p++;
            if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) return false;
            while (*p && *p != '/') p++;
        }
    }
    return true;
}

static void select_tree_path(CMEditorState *ed, const char *path) {
    for (size_t i = 0; i < ed->tree.count; i++) {
        if (strcmp(ed->tree.items[i]->path, path) == 0) {
            ed->tree_sel = i;
            break;
        }
    }
}

bool cm_ed_create_file(CMEditorState *ed, const char *dir, const char *name) {
    if (!ed || !dir || !*dir) return false;
    char clean[256];
    if (!trim_entry_name(name, clean, sizeof(clean), true)) return false;

    char base_dir[CM_MAX_PATH];
    cm_strcopy(base_dir, sizeof(base_dir), dir);
    char target[CM_MAX_PATH];
    cm_path_join(target, sizeof(target), base_dir, clean);

    char parent[CM_MAX_PATH];
    cm_path_dirname(parent, sizeof(parent), target);
    if (!cm_mkdir_p(parent)) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Failed to create parent folder");
        return false;
    }
    if (cm_file_exists(target) && cm_is_dir(target)) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "A folder named '%.180s' already exists", clean);
        return false;
    }
    if (!cm_file_exists(target)) {
        const char *starter = cm_ends_with(target, ".cm")
            ? "// New ClawMotion module\n"
            : "";
        if (!cm_write_file(target, starter, strlen(starter))) {
            snprintf(ed->status_msg, sizeof(ed->status_msg), "Failed to create %.200s", clean);
            return false;
        }
    }

    cm_ftree_refresh(&ed->tree);
    cm_ftree_set_expanded(&ed->tree, parent, true);
    cm_ed_open_file(ed, target);
    select_tree_path(ed, target);
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Created %.200s", clean);
    return true;
}

bool cm_ed_create_folder(CMEditorState *ed, const char *dir, const char *name) {
    if (!ed || !dir || !*dir) return false;
    char clean[256];
    if (!trim_entry_name(name, clean, sizeof(clean), true)) return false;

    char base_dir[CM_MAX_PATH];
    cm_strcopy(base_dir, sizeof(base_dir), dir);
    char target[CM_MAX_PATH];
    cm_path_join(target, sizeof(target), base_dir, clean);

    if (cm_file_exists(target)) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Already exists: %.200s", clean);
        return false;
    }
    if (!cm_mkdir_p(target)) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Failed to create folder");
        return false;
    }

    cm_ftree_refresh(&ed->tree);
    cm_ftree_set_expanded(&ed->tree, base_dir, true);
    select_tree_path(ed, target);
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Created folder %.200s", clean);
    return true;
}

bool cm_ed_rename_item(CMEditorState *ed, const char *old_path, const char *new_name) {
    if (!ed || !old_path || !*old_path) return false;
    char clean[256];
    if (!trim_entry_name(new_name, clean, sizeof(clean), false)) return false;

    char src[CM_MAX_PATH];
    cm_strcopy(src, sizeof(src), old_path);
    char old_abs[CM_MAX_PATH];
    cm_abspath(src, old_abs, sizeof(old_abs));
    if (strcmp(old_abs, ed->root_dir) == 0) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Cannot rename project root");
        return false;
    }

    char parent[CM_MAX_PATH];
    char target[CM_MAX_PATH];
    cm_path_dirname(parent, sizeof(parent), old_abs);
    cm_path_join(target, sizeof(target), parent, clean);
    if (strcmp(old_abs, target) == 0) return true;

    if (cm_file_exists(target) && cm_strcasecmp(old_abs, target) != 0) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Already exists: %.200s", clean);
        return false;
    }
    if (!cm_rename_path(old_abs, target)) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Rename failed");
        return false;
    }

    char new_abs[CM_MAX_PATH];
    cm_abspath(target, new_abs, sizeof(new_abs));
    size_t old_len = strlen(old_abs);
    size_t new_len = strlen(new_abs);
    for (size_t i = 0; i < ed->tab_count; i++) {
        if (strcmp(ed->tabs[i].path, old_abs) == 0) {
            cm_strcopy(ed->tabs[i].path, sizeof(ed->tabs[i].path), new_abs);
            cm_strcopy(ed->tabs[i].name, sizeof(ed->tabs[i].name), cm_path_basename(new_abs));
        } else if (old_len > 0 &&
                   strncmp(ed->tabs[i].path, old_abs, old_len) == 0 &&
                   ed->tabs[i].path[old_len] == '/') {
            size_t rest_len = strlen(ed->tabs[i].path + old_len);
            if (new_len + rest_len < sizeof(ed->tabs[i].path)) {
                char updated[CM_MAX_PATH];
                memcpy(updated, new_abs, new_len);
                memcpy(updated + new_len, ed->tabs[i].path + old_len, rest_len + 1);
                memcpy(ed->tabs[i].path, updated, new_len + rest_len + 1);
            }
        }
    }

    cm_ftree_refresh(&ed->tree);
    cm_ftree_set_expanded(&ed->tree, parent, true);
    select_tree_path(ed, new_abs);
    cm_ed_recompile(ed);
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Renamed to %.200s", clean);
    return true;
}

bool cm_ed_delete_item(CMEditorState *ed, const char *path) {
    if (!ed || !path || !*path) return false;
    char target[CM_MAX_PATH];
    cm_strcopy(target, sizeof(target), path);
    char target_abs[CM_MAX_PATH];
    cm_abspath(target, target_abs, sizeof(target_abs));
    if (strcmp(target_abs, ed->root_dir) == 0) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Cannot delete project root");
        return false;
    }

    char base[256];
    cm_strcopy(base, sizeof(base), cm_path_basename(target_abs));
    if (!cm_remove_recursive(target_abs)) {
        snprintf(ed->status_msg, sizeof(ed->status_msg), "Delete failed");
        return false;
    }

    size_t tlen = strlen(target_abs);
    for (int i = (int)ed->tab_count - 1; i >= 0; i--) {
        if (strcmp(ed->tabs[i].path, target_abs) == 0 ||
            (tlen > 0 && strncmp(ed->tabs[i].path, target_abs, tlen) == 0 &&
             ed->tabs[i].path[tlen] == '/')) {
            cm_ed_close_tab(ed, i);
        }
    }

    cm_ftree_refresh(&ed->tree);
    if (ed->tree.count == 0) {
        ed->tree_sel = 0;
    } else if (ed->tree_sel >= ed->tree.count) {
        ed->tree_sel = ed->tree.count - 1;
    }
    cm_ed_recompile(ed);
    snprintf(ed->status_msg, sizeof(ed->status_msg), "Deleted %.200s", base);
    return true;
}

void cm_ed_modal_submit(CMEditorState *ed) {
    if (ed->modal == MODAL_NEW_FILE && ed->modal_input[0]) {
        cm_ed_create_file(ed, ed->modal_target, ed->modal_input);
    } else if (ed->modal == MODAL_NEW_FOLDER && ed->modal_input[0]) {
        cm_ed_create_folder(ed, ed->modal_target, ed->modal_input);
    } else if (ed->modal == MODAL_RENAME && ed->modal_input[0]) {
        cm_ed_rename_item(ed, ed->modal_target, ed->modal_input);
    } else if (ed->modal == MODAL_DELETE_CONFIRM) {
        if (ed->modal_input[0] == 'y' || ed->modal_input[0] == 'Y') {
            cm_ed_delete_item(ed, ed->modal_target);
        }
    }
    ed->modal = MODAL_NONE;
    ed->modal_input[0] = '\0';
}

/* ---- Playback ---- */
void cm_ed_set_frame(CMEditorState *ed, int frame) {
    if (frame < 0) frame = 0;
    if (frame > ed->total_frames) frame = ed->total_frames;
    ed->frame = frame;
}

void cm_ed_step_frame(CMEditorState *ed, int delta) {
    cm_ed_set_frame(ed, ed->frame + delta);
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

/* ---- Syntax Highlighter ---- */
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
