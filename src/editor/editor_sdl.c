#ifdef HAVE_SDL2

#include "editor/editor_sdl.h"
#include "editor/editor_state.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CMColor hl_color_sdl(CMHighlightKind hk) {
    switch (hk) {
        case HL_KEYWORD:   return cm_rgba(192, 132, 252, 255);
        case HL_TYPE:      return cm_rgba(96, 165, 250, 255);
        case HL_STRING:    return cm_rgba(74, 222, 128, 255);
        case HL_NUMBER:    return cm_rgba(251, 146, 60, 255);
        case HL_COLOR_LIT: return cm_rgba(248, 113, 113, 255);
        case HL_COMMENT:   return cm_rgba(107, 114, 128, 255);
        case HL_PUNCT:     return cm_rgba(156, 163, 175, 255);
        default:           return cm_rgba(229, 231, 235, 255);
    }
}

static void draw_str_clipped(CMFramebuffer *fb, int x, int y, int max_w,
                             const char *s, CMColor c, int scale) {
    if (!s || max_w <= 0) return;
    int max_chars = max_w / (8 * scale);
    if (max_chars <= 0) return;
    char buf[256];
    int n = (int)strlen(s);
    if (n > max_chars) n = max_chars;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    memcpy(buf, s, (size_t)n);
    buf[n] = '\0';
    cm_fb_draw_text(fb, x, y, buf, c, scale, 1.0);
}

static bool point_in(int px, int py, int x, int y, int w, int h) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

int cm_run_sdl_editor(const char *start_path) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "clawmotion: SDL_Init failed: %s\n", SDL_GetError());
        return -1;
    }

    int win_w = 1280, win_h = 760;
    SDL_Window *win = SDL_CreateWindow(
        "ClawMotion Studio",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        win_w, win_h,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE
    );
    if (!win) {
        fprintf(stderr, "clawmotion: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return -1;
    }

    SDL_Renderer *ren = SDL_CreateRenderer(win, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);

    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32,
                                         SDL_TEXTUREACCESS_STREAMING, win_w, win_h);
    CMFramebuffer *ui = cm_fb_create(win_w, win_h);

    CMEditorState ed;
    cm_ed_init(&ed, start_path);

    SDL_StartTextInput();
    bool scrubbing = false;

    const int top_h    = 36;
    const int scrub_h  = 52;
    const int status_h = 26;
    const int row_h    = 22;

    while (!ed.quit) {
        int exp_w = ed.show_explorer ? 250 : 0;
        int main_h = win_h - top_h - scrub_h - status_h;
        if (main_h < 100) main_h = 100;
        int prv_w = ed.show_preview ? (win_w - exp_w) * 42 / 100 : 0;
        int ed_w  = win_w - exp_w - prv_w;
        int scrub_y = top_h + main_h;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                ed.quit = true;
            } else if (ev.type == SDL_WINDOWEVENT &&
                       ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                win_w = ev.window.data1;
                win_h = ev.window.data2;
                if (win_w < 400) win_w = 400;
                if (win_h < 300) win_h = 300;
                SDL_DestroyTexture(tex);
                tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32,
                                        SDL_TEXTUREACCESS_STREAMING, win_w, win_h);
                cm_fb_free(ui);
                ui = cm_fb_create(win_w, win_h);
            } else if (ev.type == SDL_MOUSEBUTTONUP) {
                scrubbing = false;
            } else if (ev.type == SDL_MOUSEMOTION && scrubbing) {
                int bx = 130, bw = win_w - 270;
                if (bw < 10) bw = 10;
                double frac = (double)(ev.motion.x - bx) / (double)bw;
                if (frac < 0.0) frac = 0.0;
                if (frac > 1.0) frac = 1.0;
                cm_ed_set_frame(&ed, (int)(frac * ed.total_frames));
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                int mx = ev.button.x, my = ev.button.y;
                if (ed.show_explorer && point_in(mx, my, 0, top_h, exp_w, 30)) {
                    /* Explorer toolbar buttons: [+F] [+D] [Rn] [Dl] [Rf] */
                    int bx = mx;
                    if (bx >= 10 && bx < 48) cm_ed_begin_new_file(&ed);
                    else if (bx >= 52 && bx < 90) cm_ed_begin_new_folder(&ed);
                    else if (bx >= 94 && bx < 132) cm_ed_begin_rename(&ed);
                    else if (bx >= 136 && bx < 174) cm_ed_begin_delete(&ed);
                    else if (bx >= 178 && bx < 216) cm_ftree_refresh(&ed.tree);
                } else if (ed.show_explorer && point_in(mx, my, 0, top_h + 30, exp_w, main_h - 30)) {
                    ed.focus = FOCUS_EXPLORER;
                    int r = (my - (top_h + 34)) / row_h;
                    size_t idx = ed.tree_scroll + (size_t)r;
                    CMFileNode *n = cm_ftree_get(&ed.tree, idx);
                    if (n) {
                        ed.tree_sel = idx;
                        if (n->is_dir) cm_ftree_toggle_expand(&ed.tree, n);
                        else cm_ed_open_file(&ed, n->path);
                    }
                } else if (point_in(mx, my, exp_w, top_h, ed_w, 30)) {
                    /* Tab bar click */
                    int tx = exp_w + 6;
                    for (size_t i = 0; i < ed.tab_count; i++) {
                        int tw = (int)strlen(ed.tabs[i].name) * 8 + 36;
                        if (mx >= tx && mx < tx + tw) {
                            ed.active_tab = (int)i;
                            ed.focus = FOCUS_EDITOR;
                            break;
                        }
                        tx += tw + 4;
                    }
                } else if (point_in(mx, my, exp_w, top_h + 30, ed_w, main_h - 30)) {
                    ed.focus = FOCUS_EDITOR;
                    CMTab *t = cm_ed_active_tab(&ed);
                    if (t) {
                        int r = t->scroll_y + (my - (top_h + 38)) / 18;
                        int c = t->scroll_x + (mx - (exp_w + 52)) / 8;
                        if (r < 0) r = 0;
                        if ((size_t)r >= t->line_count) r = (int)t->line_count - 1;
                        if (c < 0) c = 0;
                        if ((size_t)c > t->lines[r].len) c = (int)t->lines[r].len;
                        t->cur_row = r;
                        t->cur_col = c;
                    }
                } else if (point_in(mx, my, 0, scrub_y, win_w, scrub_h)) {
                    ed.focus = FOCUS_TIMELINE;
                    if (mx < 70) {
                        ed.playing = !ed.playing;
                        ed.last_play_ms = cm_now_ms();
                    } else {
                        scrubbing = true;
                        int bx = 130, bw = win_w - 270;
                        if (bw < 10) bw = 10;
                        double frac = (double)(mx - bx) / (double)bw;
                        if (frac < 0.0) frac = 0.0;
                        if (frac > 1.0) frac = 1.0;
                        cm_ed_set_frame(&ed, (int)(frac * ed.total_frames));
                    }
                }
            } else if (ev.type == SDL_MOUSEWHEEL) {
                int mx, my;
                SDL_GetMouseState(&mx, &my);
                if (ed.show_explorer && mx < exp_w) {
                    if (ev.wheel.y > 0 && ed.tree_sel > 0) ed.tree_sel--;
                    if (ev.wheel.y < 0 && ed.tree_sel + 1 < ed.tree.count) ed.tree_sel++;
                } else {
                    cm_ed_move_cursor(&ed, ev.wheel.y > 0 ? -3 : 3, 0);
                }
            } else if (ev.type == SDL_TEXTINPUT) {
                if (ed.modal != MODAL_NONE) {
                    if (ed.modal == MODAL_DELETE_CONFIRM) {
                        if (ev.text.text[0] == 'y' || ev.text.text[0] == 'Y') {
                            ed.modal_input[0] = 'y';
                            ed.modal_input[1] = '\0';
                            cm_ed_modal_submit(&ed);
                        } else {
                            cm_ed_modal_cancel(&ed);
                        }
                    } else {
                        size_t l = strlen(ed.modal_input);
                        size_t al = strlen(ev.text.text);
                        if (l + al < sizeof(ed.modal_input)) {
                            memcpy(ed.modal_input + l, ev.text.text, al + 1);
                        }
                    }
                } else if (ed.focus == FOCUS_EDITOR) {
                    for (const char *p = ev.text.text; *p; p++) {
                        if (*p >= 32 && *p < 127) cm_ed_insert_char(&ed, *p);
                    }
                } else if (ev.text.text[0] == ' ') {
                    ed.playing = !ed.playing;
                    ed.last_play_ms = cm_now_ms();
                } else if (ed.focus == FOCUS_EXPLORER) {
                    char ch = ev.text.text[0];
                    if (ch == 'n') cm_ed_begin_new_file(&ed);
                    else if (ch == 'N' || ch == 'f') cm_ed_begin_new_folder(&ed);
                    else if (ch == 'r') cm_ed_begin_rename(&ed);
                    else if (ch == 'd') cm_ed_begin_delete(&ed);
                    else if (ch == '.') {
                        ed.tree.show_hidden = !ed.tree.show_hidden;
                        cm_ftree_refresh(&ed.tree);
                    } else if (ch == 'R') cm_ftree_refresh(&ed.tree);
                }
            } else if (ev.type == SDL_KEYDOWN) {
                SDL_Keycode sym = ev.key.keysym.sym;
                bool ctrl = (ev.key.keysym.mod & KMOD_CTRL) != 0;

                if (ed.modal != MODAL_NONE) {
                    if (sym == SDLK_ESCAPE) cm_ed_modal_cancel(&ed);
                    else if (sym == SDLK_RETURN) cm_ed_modal_submit(&ed);
                    else if (sym == SDLK_BACKSPACE) {
                        size_t l = strlen(ed.modal_input);
                        if (l > 0) ed.modal_input[l - 1] = '\0';
                    }
                    continue;
                }

                if (ctrl && sym == SDLK_q) ed.quit = true;
                else if (ctrl && sym == SDLK_s) cm_ed_save_active(&ed);
                else if (ctrl && sym == SDLK_b) ed.show_explorer = !ed.show_explorer;
                else if (ctrl && sym == SDLK_p) ed.show_preview = !ed.show_preview;
                else if (ctrl && sym == SDLK_n) cm_ed_begin_new_file(&ed);
                else if (ctrl && sym == SDLK_r) {
                    cm_ftree_refresh(&ed.tree);
                    cm_ed_recompile(&ed);
                } else if (ctrl && sym == SDLK_w && ed.active_tab >= 0) {
                    cm_ed_close_tab(&ed, ed.active_tab);
                } else if (sym == SDLK_TAB) {
                    ed.focus = (CMEditorFocus)((ed.focus + 1) % 3);
                } else if (ed.focus == FOCUS_EXPLORER) {
                    if (sym == SDLK_UP && ed.tree_sel > 0) ed.tree_sel--;
                    else if (sym == SDLK_DOWN && ed.tree_sel + 1 < ed.tree.count) ed.tree_sel++;
                    else if (sym == SDLK_RETURN || sym == SDLK_RIGHT) {
                        CMFileNode *n = cm_ftree_get(&ed.tree, ed.tree_sel);
                        if (n) {
                            if (n->is_dir) cm_ftree_toggle_expand(&ed.tree, n);
                            else cm_ed_open_file(&ed, n->path);
                        }
                    } else if (sym == SDLK_LEFT) {
                        CMFileNode *n = cm_ftree_get(&ed.tree, ed.tree_sel);
                        if (n && n->is_dir && n->is_expanded && n->depth > 0) {
                            cm_ftree_toggle_expand(&ed.tree, n);
                        }
                    } else if (sym == SDLK_DELETE) {
                        cm_ed_begin_delete(&ed);
                    }
                } else if (ed.focus == FOCUS_EDITOR) {
                    if (sym == SDLK_UP) cm_ed_move_cursor(&ed, -1, 0);
                    else if (sym == SDLK_DOWN) cm_ed_move_cursor(&ed, 1, 0);
                    else if (sym == SDLK_LEFT) cm_ed_move_cursor(&ed, 0, -1);
                    else if (sym == SDLK_RIGHT) cm_ed_move_cursor(&ed, 0, 1);
                    else if (sym == SDLK_HOME) cm_ed_move_home(&ed);
                    else if (sym == SDLK_END) cm_ed_move_end(&ed);
                    else if (sym == SDLK_RETURN) cm_ed_insert_newline(&ed);
                    else if (sym == SDLK_BACKSPACE) cm_ed_backspace(&ed);
                    else if (sym == SDLK_DELETE) cm_ed_delete_char(&ed);
                } else if (ed.focus == FOCUS_TIMELINE) {
                    if (sym == SDLK_LEFT) cm_ed_step_frame(&ed, -1);
                    else if (sym == SDLK_RIGHT) cm_ed_step_frame(&ed, 1);
                    else if (sym == SDLK_HOME) cm_ed_set_frame(&ed, 0);
                    else if (sym == SDLK_END) cm_ed_set_frame(&ed, ed.total_frames);
                }
            }
        }

        cm_ed_tick_playback(&ed);

        /* Render entire IDE cleanly into RGBA framebuffer */
        cm_fb_clear(ui, cm_rgba(9, 9, 12, 255));

        /* Top Chrome */
        cm_fb_fill_rect(ui, 0, 0, win_w, top_h, cm_rgba(18, 16, 24, 255));
        cm_fb_fill_rect(ui, 0, top_h - 1, win_w, 1, cm_rgba(40, 38, 52, 255));
        cm_fb_fill_circle(ui, 18, top_h / 2, 5, cm_rgba(239, 68, 68, 255), 0.9);
        cm_fb_fill_circle(ui, 36, top_h / 2, 5, cm_rgba(234, 179, 8, 255), 0.9);
        cm_fb_fill_circle(ui, 54, top_h / 2, 5, cm_rgba(34, 197, 94, 255), 0.9);

        char title[256];
        snprintf(title, sizeof(title), "claw-studio / %s", cm_path_basename(ed.root_dir));
        cm_fb_draw_text(ui, 76, 14, title, cm_rgba(220, 220, 232, 255), 1, 1.0);

        size_t err_cnt = ed.project ? diag_error_count(&ed.project->diags) : 0;
        char meta[128];
        snprintf(meta, sizeof(meta), "%zu errors  |  reload %.1fms", err_cnt, ed.last_reload_ms);
        cm_fb_draw_text(ui, win_w - (int)strlen(meta) * 8 - 16, 14, meta,
                        err_cnt ? cm_rgba(248, 113, 113, 255) : cm_rgba(74, 222, 128, 255), 1, 1.0);

        /* Left Panel: File & Folder Manager */
        if (ed.show_explorer) {
            cm_fb_fill_rect(ui, 0, top_h, exp_w, main_h, cm_rgba(12, 12, 16, 255));
            cm_fb_fill_rect(ui, 0, top_h, exp_w, 30, cm_rgba(20, 18, 28, 255));
            cm_fb_fill_rect(ui, exp_w - 1, top_h, 1, main_h, cm_rgba(40, 38, 52, 255));

            /* Toolbar buttons */
            const char *btns[5] = { "+F", "+D", "Rn", "Dl", "Rf" };
            for (int b = 0; b < 5; b++) {
                int bx = 10 + b * 42;
                cm_fb_fill_rect(ui, bx, top_h + 6, 36, 18, cm_rgba(38, 34, 52, 255));
                cm_fb_draw_rect_outline(ui, bx, top_h + 6, 36, 18, cm_rgba(75, 65, 95, 255));
                cm_fb_draw_text(ui, bx + 10, top_h + 11, btns[b], cm_rgba(220, 215, 240, 255), 1, 1.0);
            }

            int list_rows = (main_h - 38) / row_h;
            if (list_rows < 1) list_rows = 1;
            if (ed.tree_sel < ed.tree_scroll) ed.tree_scroll = ed.tree_sel;
            if (ed.tree_sel >= ed.tree_scroll + (size_t)list_rows) {
                ed.tree_scroll = ed.tree_sel - (size_t)list_rows + 1;
            }
            for (int r = 0; r < list_rows; r++) {
                size_t idx = ed.tree_scroll + (size_t)r;
                if (idx >= ed.tree.count) break;
                CMFileNode *n = ed.tree.items[idx];
                int ry = top_h + 34 + r * row_h;
                if (idx == ed.tree_sel) {
                    cm_fb_fill_rect(ui, 4, ry, exp_w - 8, row_h - 2,
                                    ed.focus == FOCUS_EXPLORER
                                        ? cm_rgba(62, 32, 68, 255)
                                        : cm_rgba(30, 28, 38, 255));
                }
                int indent = n->depth * 12;
                if (indent > 72) indent = 72;
                const char *glyph = n->is_dir ? (n->is_expanded ? "v " : "> ") : "  ";
                if (n->depth == 0) glyph = "# ";
                bool mod = (!n->is_dir && cm_ed_is_file_modified(&ed, n->path));
                char label[280];
                snprintf(label, sizeof(label), "%s%s%s", glyph, n->name, mod ? " *" : "");
                CMColor tc = n->is_dir ? cm_rgba(196, 181, 253, 255)
                           : cm_ends_with(n->name, ".cm") ? cm_rgba(248, 113, 113, 255)
                           : cm_rgba(170, 175, 188, 255);
                if (idx == ed.tree_sel) tc = cm_rgba(255, 255, 255, 255);
                draw_str_clipped(ui, 10 + indent, ry + 6, exp_w - 18 - indent, label, tc, 1);
            }
        }

        /* Center Panel: Tabs + Syntax-Highlighted Code Editor */
        cm_fb_fill_rect(ui, exp_w, top_h, ed_w, main_h, cm_rgba(12, 12, 15, 255));
        cm_fb_fill_rect(ui, exp_w, top_h, ed_w, 30, cm_rgba(18, 18, 24, 255));
        cm_fb_fill_rect(ui, exp_w, top_h + 29, ed_w, 1, cm_rgba(40, 38, 52, 255));
        int tx = exp_w + 6;
        for (size_t i = 0; i < ed.tab_count; i++) {
            bool act = ((int)i == ed.active_tab);
            char lbl[160];
            snprintf(lbl, sizeof(lbl), "%s%s", ed.tabs[i].name, ed.tabs[i].modified ? "*" : "");
            int tw = (int)strlen(lbl) * 8 + 24;
            if (tx + tw > exp_w + ed_w) break;
            cm_fb_fill_rect(ui, tx, top_h + 4, tw, 25,
                            act ? cm_rgba(36, 30, 50, 255) : cm_rgba(22, 22, 28, 255));
            cm_fb_draw_text(ui, tx + 12, top_h + 12, lbl,
                            act ? cm_rgba(255, 255, 255, 255) : cm_rgba(140, 145, 160, 255), 1, 1.0);
            tx += tw + 4;
        }

        CMTab *tab = cm_ed_active_tab(&ed);
        int code_rows = (main_h - 44) / 18;
        int code_cols = (ed_w - 60) / 8;
        if (tab) {
            cm_ed_ensure_visible(&ed, code_rows, code_cols);
            for (int r = 0; r < code_rows; r++) {
                size_t li = (size_t)(tab->scroll_y + r);
                if (li >= tab->line_count) break;
                int ry = top_h + 38 + r * 18;
                bool cur_ln = ((int)li == tab->cur_row && ed.focus == FOCUS_EDITOR);
                if (cur_ln) cm_fb_fill_rect(ui, exp_w, ry - 2, ed_w, 18, cm_rgba(26, 22, 34, 255));
                char lnum[16];
                snprintf(lnum, sizeof(lnum), "%4zu", li + 1);
                cm_fb_draw_text(ui, exp_w + 8, ry + 2, lnum,
                                cur_ln ? cm_rgba(248, 113, 113, 255) : cm_rgba(85, 85, 102, 255),
                                1, 1.0);

                const CMTextLine *ln = &tab->lines[li];
                CMHighlightKind *hl = (CMHighlightKind *)malloc((ln->len + 1) * sizeof(CMHighlightKind));
                cm_ed_tokenize_line(ln->data, ln->len, hl);
                for (int c = 0; c < code_cols; c++) {
                    size_t si = (size_t)(tab->scroll_x + c);
                    if (si >= ln->len) break;
                    char ch[2] = { ln->data[si], '\0' };
                    cm_fb_draw_text(ui, exp_w + 52 + c * 8, ry + 2, ch, hl_color_sdl(hl[si]), 1, 1.0);
                }
                free(hl);
                if (cur_ln) {
                    int cx = exp_w + 52 + (tab->cur_col - tab->scroll_x) * 8;
                    cm_fb_fill_rect(ui, cx, ry, 2, 14, cm_rgba(239, 68, 68, 255));
                }
            }
        }

        /* Right Panel: True RGBA Live Viewport */
        if (ed.show_preview && prv_w > 0) {
            int px = exp_w + ed_w;
            cm_fb_fill_rect(ui, px, top_h, 1, main_h, cm_rgba(40, 38, 52, 255));
            int pad = 16;
            int vp_w = prv_w - pad * 2;
            int vp_h = vp_w * 9 / 16;
            if (vp_h > main_h - 80) {
                vp_h = main_h - 80;
                vp_w = vp_h * 16 / 9;
            }
            if (vp_w > 16 && vp_h > 16) {
                int vp_x = px + (prv_w - vp_w) / 2;
                int vp_y = top_h + (main_h - vp_h) / 2;
                CMFramebuffer *vp = cm_fb_create(vp_w, vp_h);
                double sec = (double)ed.frame / (double)(ed.fps > 0 ? ed.fps : 60);
                cm_eval_frame(ed.project, sec, vp);
                for (int y = 0; y < vp_h; y++) {
                    memcpy(ui->pixels + ((size_t)(vp_y + y) * (size_t)ui->w + (size_t)vp_x) * 4,
                           vp->pixels + ((size_t)y * (size_t)vp_w) * 4,
                           (size_t)vp_w * 4);
                }
                cm_fb_draw_rect_outline(ui, vp_x - 1, vp_y - 1, vp_w + 2, vp_h + 2,
                                        cm_rgba(65, 55, 85, 255));
                cm_fb_free(vp);

                char vinfo[128];
                snprintf(vinfo, sizeof(vinfo), "Viewport %dx%d  |  %.2fs / %.2fs",
                         ed.project ? ed.project->output.width : 1920,
                         ed.project ? ed.project->output.height : 1080,
                         sec, ed.duration);
                cm_fb_draw_text(ui, vp_x, vp_y - 18, vinfo, cm_rgba(160, 160, 180, 255), 1, 1.0);
            }
        }

        /* Bottom Timeline Scrubber */
        cm_fb_fill_rect(ui, 0, scrub_y, win_w, scrub_h, cm_rgba(16, 15, 22, 255));
        cm_fb_fill_rect(ui, 0, scrub_y, win_w, 1, cm_rgba(40, 38, 52, 255));
        cm_fb_fill_rect(ui, 12, scrub_y + 13, 52, 26, cm_rgba(220, 38, 38, 255));
        cm_fb_draw_text(ui, 20, scrub_y + 22, ed.playing ? "STOP" : "PLAY",
                        cm_rgba(255, 255, 255, 255), 1, 1.0);
        double sec = (double)ed.frame / (double)(ed.fps > 0 ? ed.fps : 60);
        char sbuf[64];
        snprintf(sbuf, sizeof(sbuf), "%.2fs", sec);
        cm_fb_draw_text(ui, 76, scrub_y + 22, sbuf, cm_rgba(248, 113, 113, 255), 1, 1.0);

        int bx = 130, bw = win_w - 270;
        if (bw > 20) {
            cm_fb_fill_rect(ui, bx, scrub_y + 22, bw, 8, cm_rgba(38, 36, 48, 255));
            int fill_w = (ed.total_frames > 0) ? (ed.frame * bw / ed.total_frames) : 0;
            cm_fb_fill_rect_grad(ui, bx, scrub_y + 22, fill_w, 8,
                                 cm_rgba(239, 68, 68, 255), cm_rgba(168, 85, 247, 255), 1.0);
            cm_fb_fill_circle(ui, bx + fill_w, scrub_y + 26, 7, cm_rgba(255, 255, 255, 255), 1.0);
        }
        char fbuf[64];
        snprintf(fbuf, sizeof(fbuf), "%d/%d @ %dfps", ed.frame, ed.total_frames, ed.fps);
        cm_fb_draw_text(ui, win_w - 128, scrub_y + 22, fbuf, cm_rgba(160, 165, 180, 255), 1, 1.0);

        /* Status Bar / Modal */
        int sy = win_h - status_h;
        if (ed.modal != MODAL_NONE) {
            cm_fb_fill_rect(ui, 0, sy, win_w, status_h, cm_rgba(88, 28, 135, 255));
            char mline[512];
            snprintf(mline, sizeof(mline), "%s%s_", ed.modal_prompt, ed.modal_input);
            cm_fb_draw_text(ui, 12, sy + 9, mline, cm_rgba(255, 255, 255, 255), 1, 1.0);
        } else {
            cm_fb_fill_rect(ui, 0, sy, win_w, status_h, cm_rgba(185, 28, 28, 255));
            cm_fb_draw_text(ui, 12, sy + 9, ed.status_msg, cm_rgba(255, 255, 255, 255), 1, 1.0);
        }

        SDL_UpdateTexture(tex, NULL, ui->pixels, ui->w * 4);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        SDL_Delay(16);
    }

    SDL_StopTextInput();
    cm_ed_free(&ed);
    cm_fb_free(ui);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

#endif
