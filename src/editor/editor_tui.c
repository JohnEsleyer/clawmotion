#include "editor/editor_tui.h"
#include "editor/editor_state.h"

#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

static struct termios g_orig_termios;
static bool g_raw_enabled = false;
static volatile sig_atomic_t g_resized = 0;

static void handle_sigwinch(int sig) {
    (void)sig;
    g_resized = 1;
}

static void disable_raw(void) {
    if (!g_raw_enabled) return;
    const char *restore = "\x1b[?1006l\x1b[?1000l\x1b[?25h\x1b[0m\x1b[?1049l";
    (void)write(STDOUT_FILENO, restore, strlen(restore));
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_orig_termios);
    g_raw_enabled = false;
}

static bool enable_raw(void) {
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return false;
    if (tcgetattr(STDIN_FILENO, &g_orig_termios) != 0) return false;
    struct termios raw = g_orig_termios;
    raw.c_iflag &= (tcflag_t)~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= (tcflag_t)~(OPOST);
    raw.c_cflag |= (tcflag_t)(CS8);
    raw.c_lflag &= (tcflag_t)~(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 1; /* 100ms timeout for smooth playback & resize */
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) return false;
    atexit(disable_raw);
    const char *enter = "\x1b[?1049h\x1b[?25l\x1b[?1000h\x1b[?1006h";
    (void)write(STDOUT_FILENO, enter, strlen(enter));
    g_raw_enabled = true;
    return true;
}

static void get_term_size(int *rows, int *cols) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        *rows = ws.ws_row;
        *cols = ws.ws_col;
    } else {
        *rows = 30;
        *cols = 100;
    }
}

static void move_to(StrBuf *sb, int row, int col) {
    sb_appendf(sb, "\x1b[%d;%dH", row, col);
}

static const char *hl_ansi(CMHighlightKind hk) {
    switch (hk) {
        case HL_KEYWORD:   return "\x1b[38;2;192;132;252m"; /* purple */
        case HL_TYPE:      return "\x1b[38;2;96;165;250m";  /* blue */
        case HL_STRING:    return "\x1b[38;2;74;222;128m";  /* green */
        case HL_NUMBER:    return "\x1b[38;2;251;146;60m";  /* orange */
        case HL_COLOR_LIT: return "\x1b[38;2;248;113;113m"; /* red */
        case HL_COMMENT:   return "\x1b[38;2;107;114;128m"; /* gray */
        case HL_PUNCT:     return "\x1b[38;2;156;163;175m"; /* light gray */
        default:           return "\x1b[38;2;229;231;235m"; /* white */
    }
}

static void pad_spaces(StrBuf *sb, int n) {
    for (int i = 0; i < n; i++) sb_append_char(sb, ' ');
}

static void render_tui(CMEditorState *ed, int rows, int cols,
                       int *out_exp_w, int *out_ed_w, int *out_main_h) {
    StrBuf sb;
    sb_init(&sb);

    int exp_w = ed->show_explorer ? (cols < 90 ? 22 : 28) : 0;
    int prv_w = (ed->show_preview && cols >= 88) ? (cols - exp_w) * 40 / 100 : 0;
    int ed_w  = cols - exp_w - prv_w;
    if (ed_w < 20) {
        prv_w = 0;
        ed_w = cols - exp_w;
    }

    int top_h    = 1;
    int status_h = 1;
    int scrub_h  = 2;
    int main_h   = rows - top_h - status_h - scrub_h;
    if (main_h < 6) main_h = 6;

    *out_exp_w  = exp_w;
    *out_ed_w   = ed_w;
    *out_main_h = main_h;

    size_t err_cnt = ed->project ? diag_error_count(&ed->project->diags) : 0;
    double sec = (double)ed->frame / (double)(ed->fps > 0 ? ed->fps : 60);

    /* Top Header Bar */
    move_to(&sb, 1, 1);
    sb_append(&sb, "\x1b[48;2;20;18;26m\x1b[38;2;248;113;113m");
    char hdr_left[256];
    snprintf(hdr_left, sizeof(hdr_left), " ClawMotion v%s  |  %s",
             CM_VERSION, cm_path_basename(ed->root_dir));
    sb_append(&sb, hdr_left);
    sb_append(&sb, "\x1b[38;2;156;163;175m");
    char hdr_right[160];
    snprintf(hdr_right, sizeof(hdr_right),
             " %s  %zu err  reload %.1fms ",
             ed->focus == FOCUS_EXPLORER ? "[EXPLORER]" :
             ed->focus == FOCUS_EDITOR   ? "[EDITOR]" : "[TIMELINE]",
             err_cnt, ed->last_reload_ms);
    int gap = cols - (int)strlen(hdr_left) - (int)strlen(hdr_right);
    if (gap > 0) pad_spaces(&sb, gap);
    sb_append(&sb, err_cnt ? "\x1b[38;2;248;113;113m" : "\x1b[38;2;74;222;128m");
    sb_append(&sb, hdr_right);
    sb_append(&sb, "\x1b[0m");

    /* Left Panel: File & Folder Manager */
    if (ed->show_explorer && exp_w > 0) {
        if (ed->tree_sel < ed->tree_scroll) ed->tree_scroll = ed->tree_sel;
        int list_h = main_h - 2;
        if (list_h < 1) list_h = 1;
        if (ed->tree_sel >= ed->tree_scroll + (size_t)list_h) {
            ed->tree_scroll = ed->tree_sel - (size_t)list_h + 1;
        }

        /* Explorer title bar */
        move_to(&sb, 2, 1);
        if (ed->focus == FOCUS_EXPLORER) {
            sb_append(&sb, "\x1b[48;2;32;24;42m\x1b[38;2;239;68;68m");
        } else {
            sb_append(&sb, "\x1b[48;2;14;14;18m\x1b[38;2;156;163;175m");
        }
        const char *etitle = " EXPLORER  [n N r d]";
        int tl = (int)strlen(etitle);
        if (tl > exp_w - 1) tl = exp_w - 1;
        sb_append_len(&sb, etitle, (size_t)tl);
        pad_spaces(&sb, exp_w - 1 - tl);
        sb_append(&sb, "\x1b[38;2;45;45;55m|\x1b[0m");

        /* Tree rows */
        for (int r = 0; r < list_h; r++) {
            move_to(&sb, 3 + r, 1);
            size_t idx = ed->tree_scroll + (size_t)r;
            if (idx < ed->tree.count) {
                CMFileNode *n = ed->tree.items[idx];
                bool sel = (idx == ed->tree_sel);
                bool mod = (!n->is_dir && cm_ed_is_file_modified(ed, n->path));

                if (sel && ed->focus == FOCUS_EXPLORER) {
                    sb_append(&sb, "\x1b[48;2;60;30;55m\x1b[38;2;255;255;255m");
                } else if (sel) {
                    sb_append(&sb, "\x1b[48;2;28;26;34m\x1b[38;2;229;231;235m");
                } else {
                    sb_append(&sb, "\x1b[48;2;9;9;12m");
                    if (n->is_dir) sb_append(&sb, "\x1b[38;2;196;181;253m");
                    else if (cm_ends_with(n->name, ".cm")) sb_append(&sb, "\x1b[38;2;248;113;113m");
                    else sb_append(&sb, "\x1b[38;2;156;163;175m");
                }

                char line[256];
                int indent = n->depth * 2;
                if (indent > 10) indent = 10;
                const char *glyph = n->is_dir ? (n->is_expanded ? "v " : "> ") : "  ";
                if (n->depth == 0) glyph = "# ";
                snprintf(line, sizeof(line), "%*s%s%s%s", indent, "", glyph,
                         n->name, mod ? " *" : "");
                int max_ch = exp_w - 1;
                int ll = (int)strlen(line);
                if (ll > max_ch) ll = max_ch;
                sb_append_len(&sb, line, (size_t)ll);
                pad_spaces(&sb, max_ch - ll);
            } else {
                sb_append(&sb, "\x1b[48;2;9;9;12m");
                pad_spaces(&sb, exp_w - 1);
            }
            sb_append(&sb, "\x1b[48;2;9;9;12m\x1b[38;2;45;45;55m|\x1b[0m");
        }

        /* Explorer footer hint */
        move_to(&sb, 2 + main_h - 1, 1);
        sb_append(&sb, "\x1b[48;2;14;14;18m\x1b[38;2;107;114;128m");
        const char *ehint = " .:dot R:ref Ctrl+B:hide";
        int hl = (int)strlen(ehint);
        if (hl > exp_w - 1) hl = exp_w - 1;
        sb_append_len(&sb, ehint, (size_t)hl);
        pad_spaces(&sb, exp_w - 1 - hl);
        sb_append(&sb, "\x1b[38;2;45;45;55m|\x1b[0m");
    }

    /* Center Panel: Tabs + Code Editor */
    int ed_x = exp_w + 1;
    move_to(&sb, 2, ed_x);
    sb_append(&sb, "\x1b[48;2;14;14;18m");
    int used = 0;
    for (size_t i = 0; i < ed->tab_count; i++) {
        bool act = ((int)i == ed->active_tab);
        char lbl[128];
        snprintf(lbl, sizeof(lbl), " %s%s ", ed->tabs[i].name, ed->tabs[i].modified ? "*" : "");
        int ll = (int)strlen(lbl);
        if (used + ll > ed_w - (prv_w ? 1 : 0)) break;
        if (act) sb_append(&sb, "\x1b[48;2;32;28;42m\x1b[38;2;255;255;255m");
        else     sb_append(&sb, "\x1b[48;2;18;18;22m\x1b[38;2;120;120;135m");
        sb_append(&sb, lbl);
        used += ll;
    }
    int rem = ed_w - (prv_w ? 1 : 0) - used;
    if (rem > 0) {
        sb_append(&sb, "\x1b[48;2;14;14;18m");
        pad_spaces(&sb, rem);
    }
    if (prv_w) sb_append(&sb, "\x1b[38;2;45;45;55m|\x1b[0m");

    CMTab *tab = cm_ed_active_tab(ed);
    int code_h = main_h - 1;
    int gutter_w = 5;
    int text_w = ed_w - gutter_w - (prv_w ? 1 : 0);
    if (text_w < 1) text_w = 1;
    if (tab) cm_ed_ensure_visible(ed, code_h, text_w);

    for (int r = 0; r < code_h; r++) {
        move_to(&sb, 3 + r, ed_x);
        if (tab && (size_t)(tab->scroll_y + r) < tab->line_count) {
            int ln_idx = tab->scroll_y + r;
            const CMTextLine *ln = &tab->lines[ln_idx];
            bool is_cur_line = (ln_idx == tab->cur_row && ed->focus == FOCUS_EDITOR);

            if (is_cur_line) sb_append(&sb, "\x1b[48;2;24;20;30m\x1b[38;2;248;113;113m");
            else             sb_append(&sb, "\x1b[48;2;12;12;15m\x1b[38;2;85;85;100m");
            sb_appendf(&sb, "%4d ", ln_idx + 1);

            CMHighlightKind *hl = (CMHighlightKind *)malloc((ln->len + 1) * sizeof(CMHighlightKind));
            cm_ed_tokenize_line(ln->data, ln->len, hl);

            if (is_cur_line) sb_append(&sb, "\x1b[48;2;24;20;30m");
            else             sb_append(&sb, "\x1b[48;2;12;12;15m");

            CMHighlightKind cur_hk = (CMHighlightKind)-1;
            for (int c = 0; c < text_w; c++) {
                size_t si = (size_t)(tab->scroll_x + c);
                bool is_cur_cell = is_cur_line && ((int)si == tab->cur_col);
                char ch = (si < ln->len) ? ln->data[si] : ' ';
                if (ch == '\t') ch = ' ';
                CMHighlightKind hk = (si < ln->len) ? hl[si] : HL_DEFAULT;
                if (is_cur_cell) {
                    sb_append(&sb, "\x1b[48;2;239;68;68m\x1b[38;2;255;255;255m");
                    sb_append_char(&sb, ch);
                    if (is_cur_line) sb_append(&sb, "\x1b[48;2;24;20;30m");
                    else             sb_append(&sb, "\x1b[48;2;12;12;15m");
                    cur_hk = (CMHighlightKind)-1;
                } else {
                    if (hk != cur_hk) {
                        sb_append(&sb, hl_ansi(hk));
                        cur_hk = hk;
                    }
                    sb_append_char(&sb, ch);
                }
            }
            free(hl);
        } else {
            sb_append(&sb, "\x1b[48;2;12;12;15m\x1b[38;2;50;50;60m");
            sb_append(&sb, "   ~ ");
            pad_spaces(&sb, text_w);
        }
        if (prv_w) sb_append(&sb, "\x1b[48;2;12;12;15m\x1b[38;2;45;45;55m|\x1b[0m");
    }

    /* Right Panel: Live Truecolor Half-Block Viewport Preview */
    if (prv_w > 0) {
        int px_x = exp_w + ed_w + 1;
        move_to(&sb, 2, px_x);
        sb_append(&sb, "\x1b[48;2;14;14;18m\x1b[38;2;192;132;252m");
        char phdr[128];
        snprintf(phdr, sizeof(phdr), " VIEWPORT %dx%d  %.2fs",
                 ed->project ? ed->project->output.width : 1920,
                 ed->project ? ed->project->output.height : 1080,
                 sec);
        int pl = (int)strlen(phdr);
        if (pl > prv_w) pl = prv_w;
        sb_append_len(&sb, phdr, (size_t)pl);
        pad_spaces(&sb, prv_w - pl);

        int vp_cols = prv_w;
        int vp_rows = code_h - 1;
        if (vp_rows < 2) vp_rows = 2;
        CMFramebuffer *fb = cm_fb_create(vp_cols, vp_rows * 2);
        cm_eval_frame(ed->project, sec, fb);

        for (int r = 0; r < vp_rows; r++) {
            move_to(&sb, 3 + r, px_x);
            for (int c = 0; c < vp_cols; c++) {
                size_t top_i = ((size_t)(r * 2) * (size_t)fb->w + (size_t)c) * 4;
                size_t bot_i = ((size_t)(r * 2 + 1) * (size_t)fb->w + (size_t)c) * 4;
                sb_appendf(&sb, "\x1b[38;2;%u;%u;%um\x1b[48;2;%u;%u;%um\xe2\x96\x80",
                           fb->pixels[top_i], fb->pixels[top_i + 1], fb->pixels[top_i + 2],
                           fb->pixels[bot_i], fb->pixels[bot_i + 1], fb->pixels[bot_i + 2]);
            }
            sb_append(&sb, "\x1b[0m");
        }
        cm_fb_free(fb);

        move_to(&sb, 3 + vp_rows, px_x);
        sb_append(&sb, "\x1b[48;2;9;9;12m\x1b[38;2;120;120;135m");
        char pftr[128];
        snprintf(pftr, sizeof(pftr), " frame %d/%d  %s",
                 ed->frame, ed->total_frames, ed->playing ? "PLAYING" : "PAUSED");
        int fl = (int)strlen(pftr);
        if (fl > prv_w) fl = prv_w;
        sb_append_len(&sb, pftr, (size_t)fl);
        pad_spaces(&sb, prv_w - fl);
    }

    /* Timeline Scrubber Bar (2 rows) */
    int scrub_row = top_h + main_h + 1;
    move_to(&sb, scrub_row, 1);
    if (ed->focus == FOCUS_TIMELINE) {
        sb_append(&sb, "\x1b[48;2;28;20;36m\x1b[38;2;248;113;113m");
    } else {
        sb_append(&sb, "\x1b[48;2;14;14;18m\x1b[38;2;156;163;175m");
    }
    char left_sc[64];
    snprintf(left_sc, sizeof(left_sc), " %s %.2fs ", ed->playing ? "||" : "|>", sec);
    char right_sc[64];
    snprintf(right_sc, sizeof(right_sc), " %d/%d @ %dfps ", ed->frame, ed->total_frames, ed->fps);
    int bar_w = cols - (int)strlen(left_sc) - (int)strlen(right_sc);
    if (bar_w < 5) bar_w = 5;
    int pos = (ed->total_frames > 0) ? (ed->frame * (bar_w - 1) / ed->total_frames) : 0;
    sb_append(&sb, left_sc);
    for (int i = 0; i < bar_w; i++) {
        if (i == pos) sb_append(&sb, "\x1b[38;2;255;255;255m#");
        else if (i < pos) sb_append(&sb, "\x1b[38;2;239;68;68m=");
        else sb_append(&sb, "\x1b[38;2;60;60;75m-");
    }
    sb_append(&sb, "\x1b[38;2;156;163;175m");
    sb_append(&sb, right_sc);
    sb_append(&sb, "\x1b[0m");

    /* Diagnostic / Track strip */
    move_to(&sb, scrub_row + 1, 1);
    sb_append(&sb, "\x1b[48;2;10;10;14m");
    if (err_cnt > 0 && ed->project->diags.count > 0) {
        const CMDiagnostic *d = &ed->project->diags.items[0];
        char dline[256];
        snprintf(dline, sizeof(dline), " ERR %s:%d:%d: %s",
                 cm_path_basename(d->file), d->line, d->col, d->message);
        sb_append(&sb, "\x1b[38;2;248;113;113m");
        int dl = (int)strlen(dline);
        if (dl > cols) dl = cols;
        sb_append_len(&sb, dline, (size_t)dl);
        pad_spaces(&sb, cols - dl);
    } else {
        sb_append(&sb, "\x1b[38;2;120;120;140m");
        const char *tl = " Timeline: intro (0.0s..3.0s)  |  outro (2.6s..6.0s) crossfade(0.4s)  |  [ / ] step";
        int dl = (int)strlen(tl);
        if (dl > cols) dl = cols;
        sb_append_len(&sb, tl, (size_t)dl);
        pad_spaces(&sb, cols - dl);
    }

    /* Bottom Status / Modal Input Bar */
    move_to(&sb, rows, 1);
    if (ed->modal != MODAL_NONE) {
        sb_append(&sb, "\x1b[48;2;88;28;135m\x1b[38;2;255;255;255m");
        char mline[512];
        snprintf(mline, sizeof(mline), " %s%s_", ed->modal_prompt, ed->modal_input);
        int ml = (int)strlen(mline);
        if (ml > cols) ml = cols;
        sb_append_len(&sb, mline, (size_t)ml);
        pad_spaces(&sb, cols - ml);
    } else {
        sb_append(&sb, "\x1b[48;2;185;28;28m\x1b[38;2;255;255;255m");
        char sline[512];
        snprintf(sline, sizeof(sline), " %s", ed->status_msg);
        int sl = (int)strlen(sline);
        if (sl > cols) sl = cols;
        sb_append_len(&sb, sline, (size_t)sl);
        pad_spaces(&sb, cols - sl);
    }
    sb_append(&sb, "\x1b[0m");

    (void)write(STDOUT_FILENO, sb.data, sb.len);
    sb_free(&sb);
}

enum {
    KEY_NONE = 0,
    KEY_UP = 1000,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_DEL,
    KEY_PGUP,
    KEY_PGDN,
    KEY_MOUSE
};

typedef struct {
    int key;
    int mx, my;
    int mb;
    bool pressed;
} KeyEv;

static KeyEv read_key(void) {
    KeyEv ev = { KEY_NONE, 0, 0, 0, false };
    unsigned char c;
    ssize_t n = read(STDIN_FILENO, &c, 1);
    if (n <= 0) return ev;

    if (c == '\x1b') {
        unsigned char seq[32];
        size_t sn = 0;
        while (sn < sizeof(seq) - 1) {
            ssize_t m = read(STDIN_FILENO, &seq[sn], 1);
            if (m <= 0) break;
            sn++;
            if (sn == 1 && seq[0] != '[' && seq[0] != 'O') break;
            if (seq[0] == '[' && ((seq[sn - 1] >= '@' && seq[sn - 1] <= '~') &&
                !(sn == 2 && seq[1] == '<'))) {
                break;
            }
            if (seq[0] == 'O' && sn == 2) break;
        }
        seq[sn] = '\0';
        if (sn == 0) {
            ev.key = '\x1b';
            return ev;
        }
        if (seq[0] == '[' && seq[1] == '<') {
            int btn = 0, mx = 0, my = 0;
            char kind = 0;
            if (sscanf((char *)seq + 2, "%d;%d;%d%c", &btn, &mx, &my, &kind) == 4) {
                ev.key     = KEY_MOUSE;
                ev.mb      = btn;
                ev.mx      = mx;
                ev.my      = my;
                ev.pressed = (kind == 'M');
                return ev;
            }
        }
        if (seq[0] == '[' || seq[0] == 'O') {
            if (seq[1] == 'A') ev.key = KEY_UP;
            else if (seq[1] == 'B') ev.key = KEY_DOWN;
            else if (seq[1] == 'C') ev.key = KEY_RIGHT;
            else if (seq[1] == 'D') ev.key = KEY_LEFT;
            else if (seq[1] == 'H') ev.key = KEY_HOME;
            else if (seq[1] == 'F') ev.key = KEY_END;
            else if (seq[1] == '3' && seq[2] == '~') ev.key = KEY_DEL;
            else if (seq[1] == '5' && seq[2] == '~') ev.key = KEY_PGUP;
            else if (seq[1] == '6' && seq[2] == '~') ev.key = KEY_PGDN;
        }
        return ev;
    }
    ev.key = c;
    return ev;
}

static void handle_mouse(CMEditorState *ed, const KeyEv *ev,
                         int rows, int cols, int exp_w, int ed_w, int main_h) {
    if (!ev->pressed) return;
    if (ev->mb == 64 || ev->mb == 65) {
        int dir = (ev->mb == 64) ? -1 : 1;
        if (ed->show_explorer && ev->mx <= exp_w) {
            if (dir < 0 && ed->tree_sel > 0) ed->tree_sel--;
            if (dir > 0 && ed->tree_sel + 1 < ed->tree.count) ed->tree_sel++;
        } else if (ed->focus == FOCUS_EDITOR || (ev->mx > exp_w && ev->mx <= exp_w + ed_w)) {
            cm_ed_move_cursor(ed, dir * 3, 0);
        }
        return;
    }

    int scrub_row = 1 + main_h + 1;
    if (ev->my == scrub_row) {
        ed->focus = FOCUS_TIMELINE;
        if (ev->mx <= 12) {
            ed->playing = !ed->playing;
            ed->last_play_ms = cm_now_ms();
        } else {
            int denom = cols - 28;
            if (denom < 1) denom = 1;
            double frac = (double)(ev->mx - 12) / (double)denom;
            if (frac < 0.0) frac = 0.0;
            if (frac > 1.0) frac = 1.0;
            cm_ed_set_frame(ed, (int)(frac * ed->total_frames));
        }
        return;
    }

    /* Click in Explorer sidebar */
    if (ed->show_explorer && ev->mx <= exp_w && ev->my >= 3 && ev->my < 3 + main_h - 2) {
        ed->focus = FOCUS_EXPLORER;
        size_t idx = ed->tree_scroll + (size_t)(ev->my - 3);
        CMFileNode *n = cm_ftree_get(&ed->tree, idx);
        if (n) {
            ed->tree_sel = idx;
            if (n->is_dir) cm_ftree_toggle_expand(&ed->tree, n);
            else cm_ed_open_file(ed, n->path);
        }
        return;
    }

    /* Click in Editor area */
    if (ev->mx > exp_w && ev->mx <= exp_w + ed_w && ev->my >= 3 && ev->my < 2 + main_h) {
        ed->focus = FOCUS_EDITOR;
        CMTab *t = cm_ed_active_tab(ed);
        if (t) {
            int row = t->scroll_y + (ev->my - 3);
            int col = t->scroll_x + (ev->mx - (exp_w + 1) - 5);
            if (row < 0) row = 0;
            if ((size_t)row >= t->line_count) row = (int)t->line_count - 1;
            if (col < 0) col = 0;
            if ((size_t)col > t->lines[row].len) col = (int)t->lines[row].len;
            t->cur_row = row;
            t->cur_col = col;
        }
    }
    (void)rows;
}

int cm_run_tui_editor(const char *start_path) {
    if (!enable_raw()) {
        fprintf(stderr, "clawmotion: interactive editor requires a TTY (use 'clawmotion check' or 'clawmotion render' in non-interactive shells).\n");
        return 1;
    }
    signal(SIGWINCH, handle_sigwinch);

    CMEditorState ed;
    cm_ed_init(&ed, start_path);

    int rows = 30, cols = 100;
    int exp_w = 26, ed_w = 40, main_h = 20;

    while (!ed.quit) {
        if (g_resized) g_resized = 0;
        get_term_size(&rows, &cols);
        cm_ed_tick_playback(&ed);
        render_tui(&ed, rows, cols, &exp_w, &ed_w, &main_h);

        KeyEv ev = read_key();
        if (ev.key == KEY_NONE) continue;

        if (ev.key == KEY_MOUSE) {
            handle_mouse(&ed, &ev, rows, cols, exp_w, ed_w, main_h);
            continue;
        }

        /* Active modal dialog input */
        if (ed.modal != MODAL_NONE) {
            if (ed.modal == MODAL_DELETE_CONFIRM) {
                if (ev.key == 'y' || ev.key == 'Y') {
                    ed.modal_input[0] = 'y';
                    ed.modal_input[1] = '\0';
                    cm_ed_modal_submit(&ed);
                } else {
                    cm_ed_modal_cancel(&ed);
                }
                continue;
            }
            if (ev.key == '\x1b') {
                cm_ed_modal_cancel(&ed);
            } else if (ev.key == '\r' || ev.key == '\n') {
                cm_ed_modal_submit(&ed);
            } else if (ev.key == 127 || ev.key == 8) {
                size_t l = strlen(ed.modal_input);
                if (l > 0) ed.modal_input[l - 1] = '\0';
            } else if (ev.key >= 32 && ev.key < 127) {
                size_t l = strlen(ed.modal_input);
                if (l + 1 < sizeof(ed.modal_input)) {
                    ed.modal_input[l] = (char)ev.key;
                    ed.modal_input[l + 1] = '\0';
                }
            }
            continue;
        }

        /* Global shortcuts */
        if (ev.key == 17) { /* Ctrl+Q */
            ed.quit = true;
            continue;
        }
        if (ev.key == 19) { /* Ctrl+S */
            cm_ed_save_active(&ed);
            continue;
        }
        if (ev.key == 2) { /* Ctrl+B */
            ed.show_explorer = !ed.show_explorer;
            if (!ed.show_explorer && ed.focus == FOCUS_EXPLORER) ed.focus = FOCUS_EDITOR;
            continue;
        }
        if (ev.key == 16) { /* Ctrl+P */
            ed.show_preview = !ed.show_preview;
            continue;
        }
        if (ev.key == 18) { /* Ctrl+R */
            cm_ftree_refresh(&ed.tree);
            cm_ed_recompile(&ed);
            snprintf(ed.status_msg, sizeof(ed.status_msg),
                     "Refreshed · reloaded in %.1fms", ed.last_reload_ms);
            continue;
        }
        if (ev.key == 14) { /* Ctrl+N */
            cm_ed_begin_new_file(&ed);
            continue;
        }
        if (ev.key == 23) { /* Ctrl+W */
            if (ed.active_tab >= 0) cm_ed_close_tab(&ed, ed.active_tab);
            continue;
        }
        if (ev.key == '\t') { /* Tab cycles panel focus */
            ed.focus = (CMEditorFocus)((ed.focus + 1) % 3);
            if (!ed.show_explorer && ed.focus == FOCUS_EXPLORER) ed.focus = FOCUS_EDITOR;
            continue;
        }

        /* Panel-specific keys */
        if (ed.focus == FOCUS_EXPLORER) {
            if (ev.key == 'q' || ev.key == '\x1b') {
                ed.quit = true;
            } else if (ev.key == KEY_UP || ev.key == 'k') {
                if (ed.tree_sel > 0) ed.tree_sel--;
            } else if (ev.key == KEY_DOWN || ev.key == 'j') {
                if (ed.tree_sel + 1 < ed.tree.count) ed.tree_sel++;
            } else if (ev.key == '\r' || ev.key == '\n' || ev.key == KEY_RIGHT || ev.key == 'l') {
                CMFileNode *n = cm_ftree_get(&ed.tree, ed.tree_sel);
                if (n) {
                    if (n->is_dir) cm_ftree_toggle_expand(&ed.tree, n);
                    else cm_ed_open_file(&ed, n->path);
                }
            } else if (ev.key == KEY_LEFT || ev.key == 'h') {
                CMFileNode *n = cm_ftree_get(&ed.tree, ed.tree_sel);
                if (n && n->is_dir && n->is_expanded && n->depth > 0) {
                    cm_ftree_toggle_expand(&ed.tree, n);
                }
            } else if (ev.key == 'n') {
                cm_ed_begin_new_file(&ed);
            } else if (ev.key == 'N' || ev.key == 'f') {
                cm_ed_begin_new_folder(&ed);
            } else if (ev.key == 'r') {
                cm_ed_begin_rename(&ed);
            } else if (ev.key == 'd' || ev.key == KEY_DEL) {
                cm_ed_begin_delete(&ed);
            } else if (ev.key == '.') {
                ed.tree.show_hidden = !ed.tree.show_hidden;
                cm_ftree_refresh(&ed.tree);
                snprintf(ed.status_msg, sizeof(ed.status_msg),
                         "Hidden files: %s", ed.tree.show_hidden ? "shown" : "hidden");
            } else if (ev.key == 'R') {
                cm_ftree_refresh(&ed.tree);
                snprintf(ed.status_msg, sizeof(ed.status_msg), "File tree refreshed");
            } else if (ev.key == ' ') {
                ed.playing = !ed.playing;
                ed.last_play_ms = cm_now_ms();
            } else if (ev.key == '[') {
                cm_ed_step_frame(&ed, -1);
            } else if (ev.key == ']') {
                cm_ed_step_frame(&ed, 1);
            }
        } else if (ed.focus == FOCUS_TIMELINE) {
            if (ev.key == 'q' || ev.key == '\x1b') {
                ed.quit = true;
            } else if (ev.key == ' ') {
                ed.playing = !ed.playing;
                ed.last_play_ms = cm_now_ms();
            } else if (ev.key == KEY_LEFT || ev.key == 'h' || ev.key == '[') {
                cm_ed_step_frame(&ed, -1);
            } else if (ev.key == KEY_RIGHT || ev.key == 'l' || ev.key == ']') {
                cm_ed_step_frame(&ed, 1);
            } else if (ev.key == KEY_DOWN) {
                cm_ed_step_frame(&ed, -10);
            } else if (ev.key == KEY_UP) {
                cm_ed_step_frame(&ed, 10);
            } else if (ev.key == KEY_HOME) {
                cm_ed_set_frame(&ed, 0);
            } else if (ev.key == KEY_END) {
                cm_ed_set_frame(&ed, ed.total_frames);
            }
        } else { /* FOCUS_EDITOR */
            if (ev.key == '\x1b') {
                ed.focus = FOCUS_EXPLORER;
            } else if (ev.key == KEY_UP) {
                cm_ed_move_cursor(&ed, -1, 0);
            } else if (ev.key == KEY_DOWN) {
                cm_ed_move_cursor(&ed, 1, 0);
            } else if (ev.key == KEY_LEFT) {
                cm_ed_move_cursor(&ed, 0, -1);
            } else if (ev.key == KEY_RIGHT) {
                cm_ed_move_cursor(&ed, 0, 1);
            } else if (ev.key == KEY_HOME) {
                cm_ed_move_home(&ed);
            } else if (ev.key == KEY_END) {
                cm_ed_move_end(&ed);
            } else if (ev.key == KEY_PGUP) {
                cm_ed_move_cursor(&ed, -10, 0);
            } else if (ev.key == KEY_PGDN) {
                cm_ed_move_cursor(&ed, 10, 0);
            } else if (ev.key == '\r' || ev.key == '\n') {
                cm_ed_insert_newline(&ed);
            } else if (ev.key == 127 || ev.key == 8) {
                cm_ed_backspace(&ed);
            } else if (ev.key == KEY_DEL) {
                cm_ed_delete_char(&ed);
            } else if (ev.key >= 32 && ev.key < 127) {
                cm_ed_insert_char(&ed, (char)ev.key);
            }
        }
    }

    cm_ed_free(&ed);
    disable_raw();
    return 0;
}
