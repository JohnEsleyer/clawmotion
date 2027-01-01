#include "core/common.h"
#include "core/evaluator.h"
#include "core/fs_tree.h"
#include "core/image_out.h"
#include "core/parser.h"
#include "core/project.h"
#include "editor/editor_tui.h"
#ifdef HAVE_SDL2
#include "editor/editor_sdl.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(void) {
    printf(
        "ClawMotion v%s - Native C Motion Graphics Engine & Editor\n"
        "\n"
        "Usage:\n"
        "  clawmotion .                      Open current directory in the editor\n"
        "  clawmotion <dir|file.cm>          Open project or file in the editor\n"
        "  clawmotion init [dir]             Scaffold a starter project\n"
        "  clawmotion check [dir]            Validate syntax, imports, and comps\n"
        "  clawmotion tree [dir]             Print project files and module graph\n"
        "  clawmotion ast <file.cm>          Print parsed AST for a .cm file\n"
        "  clawmotion render [dir] [opts]    Render frame(s) to BMP/PPM\n"
        "  clawmotion version                Show version and build backend\n"
        "  clawmotion help                   Show this help message\n"
        "\n"
        "Editor options:\n"
        "  --gui                             Force native SDL2 GUI window\n"
        "  --tui                             Force ANSI Terminal Studio\n"
        "\n"
        "Render options:\n"
        "  -t <sec>                          Timestamp in seconds (default: 1.9)\n"
        "  -f <frame>                        Frame index (overrides -t)\n"
        "  -w <width>                        Output width (default: 640)\n"
        "  -h <height>                       Output height (default: 360)\n"
        "  -o <file.bmp|file.ppm>            Output file path (default: out.bmp)\n"
        "  --seq <dir> --from <s> --to <s>   Render an image sequence (default fps step)\n"
        "  --step <sec>                      Sequence step override\n",
        CM_VERSION
    );
}

static void print_diags(const CMDiagList *diags) {
    for (size_t i = 0; i < diags->count; i++) {
        const CMDiagnostic *d = &diags->items[i];
        fprintf(stderr, "%s:%d:%d: %s: %s\n",
                d->file, d->line, d->col,
                d->is_error ? "error" : "warning",
                d->message);
    }
}

static int cmd_init(const char *dir) {
    if (!dir) dir = ".";
    if (!cm_project_init_scaffold(dir)) {
        fprintf(stderr, "clawmotion: failed to initialize project in '%s'\n", dir);
        return 1;
    }
    printf("Initialized ClawMotion project in '%s'\n", dir);
    printf("  palette.cm\n  title.cm\n  main.cm\n");
    printf("Open it with: clawmotion %s\n", dir);
    return 0;
}

static int cmd_check(const char *dir) {
    CMProject *proj = cm_project_load(dir ? dir : ".", NULL, NULL);
    print_diags(&proj->diags);
    size_t errs = diag_error_count(&proj->diags);
    if (errs == 0) {
        printf("OK  %zu module(s) linked  |  %dx%d @ %dfps  |  %.2fs  |  %.1fms\n",
               proj->module_count,
               proj->output.width, proj->output.height, proj->output.fps,
               cm_project_duration(proj), proj->load_ms);
    } else {
        fprintf(stderr, "FAILED  %zu error(s)\n", errs);
    }
    cm_project_free(proj);
    return errs == 0 ? 0 : 1;
}

static void print_tree_node(const CMFileNode *n) {
    if (n->depth == 0) {
        printf("%s/\n", n->name);
    } else {
        for (int i = 0; i < n->depth - 1; i++) printf("│   ");
        printf("├── %s%s\n", n->name, n->is_dir ? "/" : "");
    }
    for (size_t i = 0; i < n->child_count; i++) {
        print_tree_node(n->children[i]);
    }
}

static int cmd_tree(const char *dir) {
    CMFileTree ft;
    cm_ftree_init(&ft, dir ? dir : ".");
    printf("Project Files:\n");
    if (ft.root) print_tree_node(ft.root);
    cm_ftree_free(&ft);

    CMProject *proj = cm_project_load(dir ? dir : ".", NULL, NULL);
    if (proj->module_count > 0) {
        printf("\nModule Graph:\n");
        for (size_t i = 0; i < proj->module_count; i++) {
            const CMModule *m = proj->modules[i];
            char rel[CM_MAX_PATH];
            cm_relpath(proj->root_dir, m->path, rel, sizeof(rel));
            printf("  %s", rel);
            if (m->import_count > 0) {
                printf("  <- ");
                for (size_t j = 0; j < m->import_count; j++) {
                    if (j > 0) printf(", ");
                    printf("%s", m->imports[j].from_path);
                }
            }
            printf("\n");
        }
    }
    cm_project_free(proj);
    return 0;
}

static int cmd_ast(const char *file) {
    if (!file) {
        fprintf(stderr, "clawmotion ast: missing file path\n");
        return 1;
    }
    char *src = cm_read_file(file, NULL);
    if (!src) {
        fprintf(stderr, "clawmotion ast: cannot read '%s'\n", file);
        return 1;
    }
    CMDiagList diags;
    diag_init(&diags);
    CMModule *mod = cm_parse_module(file, src, &diags);
    free(src);
    print_diags(&diags);

    StrBuf out;
    sb_init(&out);
    cm_module_dump_ast(mod, &out);
    printf("%s", out.data ? out.data : "");
    sb_free(&out);

    size_t errs = diag_error_count(&diags);
    cm_module_free(mod);
    diag_free(&diags);
    return errs == 0 ? 0 : 1;
}

static bool write_image_auto(const char *path, const CMFramebuffer *fb) {
    if (cm_ends_with(path, ".ppm")) return cm_write_ppm(path, fb);
    return cm_write_bmp(path, fb);
}

static int cmd_render(int argc, char **argv) {
    const char *dir     = ".";
    const char *out     = "out.bmp";
    const char *seq_dir = NULL;
    double t_sec = 1.9, seq_from = 0.0, seq_to = -1.0, seq_step = 0.0;
    int frame_override = -1;
    int w = 640, h = 360;

    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) t_sec = atof(argv[++i]);
        else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) frame_override = atoi(argv[++i]);
        else if (strcmp(argv[i], "-w") == 0 && i + 1 < argc) w = atoi(argv[++i]);
        else if (strcmp(argv[i], "-h") == 0 && i + 1 < argc) h = atoi(argv[++i]);
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out = argv[++i];
        else if (strcmp(argv[i], "--seq") == 0 && i + 1 < argc) seq_dir = argv[++i];
        else if (strcmp(argv[i], "--from") == 0 && i + 1 < argc) seq_from = atof(argv[++i]);
        else if (strcmp(argv[i], "--to") == 0 && i + 1 < argc) seq_to = atof(argv[++i]);
        else if (strcmp(argv[i], "--step") == 0 && i + 1 < argc) seq_step = atof(argv[++i]);
        else if (argv[i][0] != '-') dir = argv[i];
    }

    CMProject *proj = cm_project_load(dir, NULL, NULL);
    print_diags(&proj->diags);
    if (diag_error_count(&proj->diags) > 0) {
        cm_project_free(proj);
        return 1;
    }

    if (frame_override >= 0) {
        int fps = proj->output.fps > 0 ? proj->output.fps : 60;
        t_sec = (double)frame_override / (double)fps;
    }

    CMFramebuffer *fb = cm_fb_create(w, h);
    if (seq_dir) {
        cm_mkdir_p(seq_dir);
        if (seq_to < 0.0) seq_to = cm_project_duration(proj);
        int fps = proj->output.fps > 0 ? proj->output.fps : 60;
        if (seq_step <= 0.0) seq_step = 1.0 / (double)fps;
        if (seq_step <= 0.0) seq_step = 0.1;
        double span = seq_to - seq_from;
        if (span < 0.0) span = 0.0;
        int total = (int)floor(span / seq_step + 1e-6) + 1;
        int idx = 0;
        for (int i = 0; i < total; i++) {
            double t = seq_from + (double)i * seq_step;
            cm_eval_frame(proj, t, fb);
            char p[CM_MAX_PATH];
            snprintf(p, sizeof(p), "%s/frame_%04d.bmp", seq_dir, idx++);
            write_image_auto(p, fb);
        }
        printf("Rendered %d frames (%dx%d) -> %s/\n", idx, w, h, seq_dir);
    } else {
        cm_eval_frame(proj, t_sec, fb);
        if (!write_image_auto(out, fb)) {
            fprintf(stderr, "clawmotion render: failed writing '%s'\n", out);
            cm_fb_free(fb);
            cm_project_free(proj);
            return 1;
        }
        printf("Rendered %.2fs (%dx%d) -> %s\n", t_sec, w, h, out);
    }

    cm_fb_free(fb);
    cm_project_free(proj);
    return 0;
}

static int launch_editor(const char *path, bool force_gui, bool force_tui) {
#ifdef HAVE_SDL2
    if (!force_tui) {
        const char *disp = getenv("DISPLAY");
        const char *way  = getenv("WAYLAND_DISPLAY");
        bool has_display = (disp && *disp) || (way && *way);
#ifdef __APPLE__
        has_display = true;
#endif
        if (force_gui || has_display) {
            int rc = cm_run_sdl_editor(path);
            if (rc >= 0 || force_gui) return rc < 0 ? 1 : rc;
        }
    }
#else
    if (force_gui) {
        fprintf(stderr, "clawmotion: SDL2 GUI backend was not compiled in; launching TUI Studio.\n");
    }
#endif
    return cm_run_tui_editor(path);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 0;
    }

    bool force_gui = false, force_tui = false;
    const char *target = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--gui") == 0) force_gui = true;
        else if (strcmp(argv[i], "--tui") == 0) force_tui = true;
        else if (!target) target = argv[i];
    }

    if (!target) {
        return launch_editor(".", force_gui, force_tui);
    }

    if (strcmp(target, "help") == 0 || strcmp(target, "-h") == 0 || strcmp(target, "--help") == 0) {
        print_usage();
        return 0;
    }
    if (strcmp(target, "version") == 0 || strcmp(target, "-v") == 0 || strcmp(target, "--version") == 0) {
#ifdef HAVE_SDL2
        printf("clawmotion %s (backends: SDL2 GUI + ANSI TUI Studio)\n", CM_VERSION);
#else
        printf("clawmotion %s (backend: ANSI TUI Studio)\n", CM_VERSION);
#endif
        return 0;
    }
    if (strcmp(target, "init") == 0) {
        return cmd_init(argc > 2 ? argv[2] : ".");
    }
    if (strcmp(target, "check") == 0) {
        return cmd_check(argc > 2 ? argv[2] : ".");
    }
    if (strcmp(target, "tree") == 0) {
        return cmd_tree(argc > 2 ? argv[2] : ".");
    }
    if (strcmp(target, "ast") == 0) {
        return cmd_ast(argc > 2 ? argv[2] : NULL);
    }
    if (strcmp(target, "render") == 0) {
        return cmd_render(argc - 2, argv + 2);
    }

    /* Default: open path (e.g. `clawmotion .`, `clawmotion my-proj`, `clawmotion main.cm`) */
    return launch_editor(target, force_gui, force_tui);
}
