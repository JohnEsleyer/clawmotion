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

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} CMTextLine;

typedef struct {
    char        path[CM_MAX_PATH];
    char        name[256];
    CMTextLine *lines;
    size_t      line_count;
    int         cur_row;
    int         cur_col;
    int         scroll_y;
    int         scroll_x;
    bool        modified;
} CMTab;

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
bool cm_ed_open_file(CMEditorState *ed, const char *path);
void cm_ed_close_tab(CMEditorState *ed, int idx);
bool cm_ed_save_active(CMEditorState *ed);
bool cm_ed_is_file_modified(const CMEditorState *ed, const char *path);
CMTab *cm_ed_active_tab(CMEditorState *ed);
char  *cm_ed_tab_to_string(const CMTab *tab, size_t *out_len);

/* Text editing operations on active tab */
void cm_ed_insert_char(CMEditorState *ed, char ch);
void cm_ed_insert_newline(CMEditorState *ed);
void cm_ed_backspace(CMEditorState *ed);
void cm_ed_delete_char(CMEditorState *ed);
void cm_ed_move_cursor(CMEditorState *ed, int dr, int dc);
void cm_ed_move_home(CMEditorState *ed);
void cm_ed_move_end(CMEditorState *ed);
void cm_ed_ensure_visible(CMEditorState *ed, int view_rows, int view_cols);

/* File & Folder Manager modal actions */
void cm_ed_begin_new_file(CMEditorState *ed);
void cm_ed_begin_new_folder(CMEditorState *ed);
void cm_ed_begin_rename(CMEditorState *ed);
void cm_ed_begin_delete(CMEditorState *ed);
void cm_ed_modal_submit(CMEditorState *ed);
void cm_ed_modal_cancel(CMEditorState *ed);

/* Timeline controls */
void cm_ed_set_frame(CMEditorState *ed, int frame);
void cm_ed_step_frame(CMEditorState *ed, int delta);
void cm_ed_tick_playback(CMEditorState *ed);

/* Syntax tokenizer for a single line */
void cm_ed_tokenize_line(const char *line, size_t len, CMHighlightKind *out_hl);

#endif
