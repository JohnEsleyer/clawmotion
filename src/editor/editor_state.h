#ifndef CLAWMOTION_EDITOR_STATE_H
#define CLAWMOTION_EDITOR_STATE_H

#include "core/common.h"
#include "core/fs_tree.h"
#include "core/project.h"
#include "core/evaluator.h"

typedef enum {
    FOCUS_EXPLORER = 0,
    FOCUS_EDITOR   = 1,
    FOCUS_TIMELINE = 2
} CMEditorFocus;

typedef enum {
    VIEW_CODE     = 0,
    VIEW_TIMELINE = 1
} CMCenterView;

typedef enum {
    MODAL_NONE = 0,
    MODAL_NEW_FILE,
    MODAL_NEW_FOLDER,
    MODAL_RENAME,
    MODAL_DELETE_CONFIRM
} CMModalKind;

typedef enum {
    HL_DEFAULT = 0,
    HL_KEYWORD,
    HL_IDENT,
    HL_TYPE,
    HL_STRING,
    HL_NUMBER,
    HL_COLOR_LIT,
    HL_COMMENT,
    HL_PUNCT
} CMHighlightKind;

typedef enum {
    CM_FKIND_DIR = 0,
    CM_FKIND_CM,
    CM_FKIND_CODE,
    CM_FKIND_IMAGE,
    CM_FKIND_MEDIA,
    CM_FKIND_DOC,
    CM_FKIND_GENERIC
} CMFileKind;

typedef enum {
    UNDO_ACT_NONE = 0,
    UNDO_ACT_TYPE,
    UNDO_ACT_DELETE,
    UNDO_ACT_OTHER
} CMUndoAct;

typedef struct {
    char  *text;
    size_t len;
    int    cur_row;
    int    cur_col;
    bool   has_sel;
    int    sel_row;
    int    sel_col;
    int    rev_id;
} CMUndoEntry;

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} CMTextLine;

typedef struct {
    char         path[CM_MAX_PATH];
    char         name[256];
    CMTextLine  *lines;
    size_t       line_count;
    int          cur_row;
    int          cur_col;
    bool         has_sel;
    int          sel_row;   /* selection anchor */
    int          sel_col;
    int          scroll_y;
    int          scroll_x;
    bool         modified;

    /* Undo / Redo */
    CMUndoEntry *undo;
    size_t       undo_count;
    size_t       undo_cap;
    CMUndoEntry *redo;
    size_t       redo_count;
    size_t       redo_cap;
    int          cur_rev_id;
    int          next_rev_id;
    int          saved_rev_id;
    CMUndoAct    last_undo_act;
    double       last_undo_ms;
} CMTab;

/* Multi-line Timeline representation translated from AST */
typedef enum {
    TL_ITEM_TRACK = 0,
    TL_ITEM_CLIP,
    TL_ITEM_LAYER,
    TL_ITEM_PROP
} CMTimelineItemKind;

typedef struct {
    CMTimelineItemKind kind;
    int     depth;          /* 0=track, 1=clip, 2=layer, 3=prop anim */
    int     parent_idx;     /* -1 if root */
    bool    has_children;
    char    key[256];       /* stable key for collapse state */
    char    label[128];
    char    detail[160];
    char    easing[32];
    char    trans_name[32];
    double  start_sec;
    double  end_sec;
    double  trans_dur;
    bool    has_trans;
    CMColor color;
    CMColor color2;
    char    file[CM_MAX_PATH];
    int     line;
} CMTimelineItem;

typedef struct {
    char          root_dir[CM_MAX_PATH];
    CMFileTree    tree;
    size_t        tree_sel;
    size_t        tree_scroll;
    bool          show_explorer;
    bool          show_preview;

    CMTab        *tabs;
    size_t        tab_count;
    int           active_tab;

    CMCenterView  center_view;
    CMEditorFocus focus;

    CMProject    *project;
    double        duration;
    int           fps;
    int           total_frames;
    int           frame;
    bool          playing;
    double        last_play_ms;
    double        play_accum_sec;
    double        last_reload_ms;

    /* Live debounced recompile after edits */
    bool          dirty_compile;
    double        last_edit_ms;

    /* Clipboard fallback (for non-SDL / TUI) */
    char         *clipboard;

    /* Multi-line Timeline view state */
    CMTimelineItem *tl_items;
    size_t          tl_count;
    size_t          tl_cap;
    char          (*tl_collapsed_keys)[256];
    size_t          tl_collapsed_count;
    int             tl_selected;
    double          tl_zoom;       /* px per second */
    double          tl_scroll_x;   /* seconds */
    double          tl_scroll_y;   /* pixels */

    CMModalKind   modal;
    char          modal_prompt[128];
    char          modal_input[256];
    char          modal_target[CM_MAX_PATH];

    char          status_msg[256];
    bool          quit;
} CMEditorState;

void cm_ed_init(CMEditorState *ed, const char *start_path);
void cm_ed_free(CMEditorState *ed);

void cm_ed_recompile(CMEditorState *ed);
void cm_ed_tick_recompile(CMEditorState *ed);
bool cm_ed_open_file(CMEditorState *ed, const char *path);
void cm_ed_jump_to(CMEditorState *ed, const char *path, int line_1based);
void cm_ed_close_tab(CMEditorState *ed, int idx);
bool cm_ed_save_active(CMEditorState *ed);
bool cm_ed_is_file_modified(const CMEditorState *ed, const char *path);
CMTab *cm_ed_active_tab(CMEditorState *ed);
char  *cm_ed_tab_to_string(const CMTab *tab, size_t *out_len);
CMFileKind cm_ed_classify_file(const CMFileNode *node);

/* Selection helpers */
bool  cm_ed_get_selection(const CMTab *t, int *r0, int *c0, int *r1, int *c1);
void  cm_ed_clear_selection(CMEditorState *ed);
void  cm_ed_select_all(CMEditorState *ed);
void  cm_ed_select_word_at(CMEditorState *ed, int row, int col);
void  cm_ed_select_line(CMEditorState *ed, int row);
char *cm_ed_get_selected_text(const CMEditorState *ed);
bool  cm_ed_delete_selection(CMEditorState *ed);

/* Undo / Redo */
bool  cm_ed_undo(CMEditorState *ed);
bool  cm_ed_redo(CMEditorState *ed);

/* Text editing operations on active tab */
void cm_ed_insert_char(CMEditorState *ed, char ch);
void cm_ed_insert_text(CMEditorState *ed, const char *text);
void cm_ed_insert_newline(CMEditorState *ed);
void cm_ed_indent_selection(CMEditorState *ed, bool outdent);
void cm_ed_backspace(CMEditorState *ed);
void cm_ed_delete_char(CMEditorState *ed);
void cm_ed_move_cursor(CMEditorState *ed, int dr, int dc);
void cm_ed_move_cursor_ext(CMEditorState *ed, int dr, int dc, bool extend_sel);
void cm_ed_move_word(CMEditorState *ed, int dir, bool extend_sel);
void cm_ed_move_home_ext(CMEditorState *ed, bool extend_sel);
void cm_ed_move_end_ext(CMEditorState *ed, bool extend_sel);
void cm_ed_move_home(CMEditorState *ed);
void cm_ed_move_end(CMEditorState *ed);
void cm_ed_set_cursor(CMEditorState *ed, int row, int col, bool extend_sel);
void cm_ed_ensure_visible(CMEditorState *ed, int view_rows, int view_cols);

/* Direct file & folder operations (used by inline UI and modals) */
bool cm_ed_create_file(CMEditorState *ed, const char *dir, const char *name);
bool cm_ed_create_folder(CMEditorState *ed, const char *dir, const char *name);
bool cm_ed_rename_item(CMEditorState *ed, const char *old_path, const char *new_name);
bool cm_ed_delete_item(CMEditorState *ed, const char *path);

/* File & Folder Manager modal actions */
void cm_ed_begin_new_file(CMEditorState *ed);
void cm_ed_begin_new_folder(CMEditorState *ed);
void cm_ed_begin_rename(CMEditorState *ed);
void cm_ed_begin_delete(CMEditorState *ed);
void cm_ed_modal_submit(CMEditorState *ed);
void cm_ed_modal_cancel(CMEditorState *ed);

/* Timeline controls & AST translation */
void cm_ed_rebuild_timeline(CMEditorState *ed);
bool cm_ed_tl_is_collapsed(const CMEditorState *ed, const char *key);
void cm_ed_tl_toggle_collapse(CMEditorState *ed, const char *key);
bool cm_ed_tl_item_visible(const CMEditorState *ed, size_t idx);
void cm_ed_set_frame(CMEditorState *ed, int frame);
void cm_ed_step_frame(CMEditorState *ed, int delta);
void cm_ed_tick_playback(CMEditorState *ed);

/* Syntax tokenizer for a single line */
void cm_ed_tokenize_line(const char *line, size_t len, CMHighlightKind *out_hl);

#endif
