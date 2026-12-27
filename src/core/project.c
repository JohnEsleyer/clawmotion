#include "core/project.h"
#include "core/parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CMModule *find_loaded(const CMProject *proj, const char *abs_path) {
    for (size_t i = 0; i < proj->module_count; i++) {
        if (strcmp(proj->modules[i]->path, abs_path) == 0) return proj->modules[i];
    }
    return NULL;
}

static bool is_in_stack(char **stack, size_t depth, const char *abs_path) {
    for (size_t i = 0; i < depth; i++) {
        if (strcmp(stack[i], abs_path) == 0) return true;
    }
    return false;
}

static CMModule *load_module_rec(CMProject *proj, const char *abs_path,
                                 const char *override_file, const char *override_src,
                                 char **stack, size_t depth) {
    CMModule *existing = find_loaded(proj, abs_path);
    if (existing) return existing;

    if (is_in_stack(stack, depth, abs_path)) {
        diag_add(&proj->diags, abs_path, 1, 1, true, "circular import detected");
        return NULL;
    }

    char *src = NULL;
    bool free_src = false;
    if (override_file && override_src && strcmp(override_file, abs_path) == 0) {
        src = (char *)override_src;
    } else {
        src = cm_read_file(abs_path, NULL);
        free_src = true;
    }
    if (!src) {
        diag_add(&proj->diags, abs_path, 1, 1, true, "cannot read module file '%s'", abs_path);
        return NULL;
    }

    CMModule *mod = cm_parse_module(abs_path, src, &proj->diags);
    if (free_src) free(src);

    proj->modules = (CMModule **)realloc(proj->modules,
                        (proj->module_count + 1) * sizeof(CMModule *));
    proj->modules[proj->module_count++] = mod;

    char dir[CM_MAX_PATH];
    cm_path_dirname(dir, sizeof(dir), abs_path);

    char **next_stack = (char **)malloc((depth + 1) * sizeof(char *));
    for (size_t i = 0; i < depth; i++) next_stack[i] = stack[i];
    next_stack[depth] = (char *)abs_path;

    for (size_t i = 0; i < mod->import_count; i++) {
        const CMImportDecl *im = &mod->imports[i];
        char joined[CM_MAX_PATH];
        char resolved[CM_MAX_PATH];
        cm_path_join(joined, sizeof(joined), dir, im->from_path);
        cm_abspath(joined, resolved, sizeof(resolved));
        CMModule *dep = load_module_rec(proj, resolved, override_file, override_src,
                                        next_stack, depth + 1);
        if (!dep) {
            diag_add(&proj->diags, mod->path, im->line, im->col, true,
                     "failed to resolve import '%s'", im->from_path);
            continue;
        }
        /* Validate imported symbol names exist */
        for (size_t s = 0; s < im->name_count; s++) {
            const char *sym = im->names[s];
            bool found = false;
            for (size_t k = 0; k < dep->const_count; k++) {
                if (strcmp(dep->consts[k].name, sym) == 0) { found = true; break; }
            }
            if (!found) {
                for (size_t k = 0; k < dep->comp_count; k++) {
                    if (strcmp(dep->comps[k].name, sym) == 0) { found = true; break; }
                }
            }
            if (!found) {
                diag_add(&proj->diags, mod->path, im->line, im->col, true,
                         "symbol '%s' is not exported by '%s'", sym, im->from_path);
            }
        }
    }
    free(next_stack);
    return mod;
}

CMProject *cm_project_load(const char *path,
                           const char *override_file,
                           const char *override_src) {
    double t0 = cm_now_ms();
    CMProject *proj = (CMProject *)calloc(1, sizeof(CMProject));
    diag_init(&proj->diags);
    proj->output.width  = 1920;
    proj->output.height = 1080;
    proj->output.fps    = 60;
    cm_strcopy(proj->output.format, sizeof(proj->output.format), "mp4");

    char abs_in[CM_MAX_PATH];
    cm_abspath(path ? path : ".", abs_in, sizeof(abs_in));

    if (cm_is_dir(abs_in)) {
        cm_strcopy(proj->root_dir, sizeof(proj->root_dir), abs_in);
        cm_path_join(proj->entry_file, sizeof(proj->entry_file), abs_in, "main.cm");
    } else {
        cm_strcopy(proj->entry_file, sizeof(proj->entry_file), abs_in);
        cm_path_dirname(proj->root_dir, sizeof(proj->root_dir), abs_in);
        /* Prefer main.cm in same dir if present as entry root */
        char maybe_main[CM_MAX_PATH];
        cm_path_join(maybe_main, sizeof(maybe_main), proj->root_dir, "main.cm");
        if (cm_file_exists(maybe_main)) {
            cm_strcopy(proj->entry_file, sizeof(proj->entry_file), maybe_main);
        }
    }

    char abs_ov[CM_MAX_PATH];
    const char *ov_ptr = NULL;
    if (override_file) {
        cm_abspath(override_file, abs_ov, sizeof(abs_ov));
        ov_ptr = abs_ov;
    }

    if (cm_file_exists(proj->entry_file)) {
        CMModule *entry = load_module_rec(proj, proj->entry_file, ov_ptr, override_src, NULL, 0);
        if (entry) {
            proj->main_module = entry;
            if (entry->output.present) proj->output = entry->output;
            for (size_t i = 0; i < entry->comp_count; i++) {
                if (strcmp(entry->comps[i].name, "Main") == 0) {
                    proj->main_comp = &entry->comps[i];
                    break;
                }
            }
            if (!proj->main_comp && entry->comp_count > 0) {
                proj->main_comp = &entry->comps[0];
            }
        }
    } else {
        diag_add(&proj->diags, proj->entry_file, 1, 1, false,
                 "no main.cm found in project directory");
    }

    proj->load_ms = cm_now_ms() - t0;
    return proj;
}

void cm_project_free(CMProject *proj) {
    if (!proj) return;
    for (size_t i = 0; i < proj->module_count; i++) {
        cm_module_free(proj->modules[i]);
    }
    free(proj->modules);
    diag_free(&proj->diags);
    free(proj);
}

const CMConstDecl *cm_project_find_const(const CMProject *proj, const char *name) {
    if (!proj || !name) return NULL;
    for (size_t i = 0; i < proj->module_count; i++) {
        const CMModule *m = proj->modules[i];
        for (size_t j = 0; j < m->const_count; j++) {
            if (strcmp(m->consts[j].name, name) == 0) return &m->consts[j];
        }
    }
    return NULL;
}

const CMComp *cm_project_find_comp(const CMProject *proj, const char *name) {
    if (!proj || !name) return NULL;
    for (size_t i = 0; i < proj->module_count; i++) {
        const CMModule *m = proj->modules[i];
        for (size_t j = 0; j < m->comp_count; j++) {
            if (strcmp(m->comps[j].name, name) == 0) return &m->comps[j];
        }
    }
    return NULL;
}

const CMComp *cm_project_find_comp_with_module(const CMProject *proj, const char *name,
                                               const CMModule **out_mod) {
    if (out_mod) *out_mod = NULL;
    if (!proj || !name) return NULL;
    for (size_t i = 0; i < proj->module_count; i++) {
        const CMModule *m = proj->modules[i];
        for (size_t j = 0; j < m->comp_count; j++) {
            if (strcmp(m->comps[j].name, name) == 0) {
                if (out_mod) *out_mod = m;
                return &m->comps[j];
            }
        }
    }
    return NULL;
}

CMColor cm_project_resolve_color(const CMProject *proj, const CMExpr *expr,
                                 CMColor fallback) {
    if (!expr) return fallback;
    if (expr->kind == EXPR_COLOR) return expr->color;
    if (expr->kind == EXPR_IDENT && expr->str) {
        const CMConstDecl *c = cm_project_find_const(proj, expr->str);
        if (c && c->value && c->value->kind == EXPR_COLOR) return c->value->color;
    }
    return fallback;
}

bool cm_project_init_scaffold(const char *dir) {
    if (!cm_mkdir_p(dir)) return false;

    const char *palette_cm =
        "// Shared tokens imported across scenes\n"
        "\n"
        "export const bg      = #030005\n"
        "export const crimson = #EF4444\n"
        "export const violet  = #A855F7\n"
        "export const ink     = #F5F5F7\n"
        "\n"
        "export const display = font(\"Inter\", weight: 700)\n";

    const char *title_cm =
        "import { crimson, violet, ink, display } from \"./palette.cm\"\n"
        "\n"
        "export comp TitleCard(text: string, accent: color) {\n"
        "  duration 3.0s\n"
        "\n"
        "  layer headline = Text(text) {\n"
        "    font: display\n"
        "    size: 96px\n"
        "    color: ink\n"
        "    pos: (0, 0) -> ease_out(0.8s) (0, -12)\n"
        "    opacity: 0% -> cubic(0.6s) 100%\n"
        "  }\n"
        "\n"
        "  layer rule = Rect(240px, 4px) {\n"
        "    fill: linear(accent, violet)\n"
        "    pos: (0, 64)\n"
        "    scale_x: 0% -> ease_out(0.7s) 100%\n"
        "  }\n"
        "}\n";

    const char *main_cm =
        "import { bg, crimson } from \"./palette.cm\"\n"
        "import { TitleCard } from \"./title.cm\"\n"
        "\n"
        "output {\n"
        "  size: 1920x1080\n"
        "  fps: 60\n"
        "  format: mp4\n"
        "}\n"
        "\n"
        "// Root composition\n"
        "export comp Main() {\n"
        "  duration 6.0s\n"
        "  background: bg\n"
        "\n"
        "  track intro {\n"
        "    at 0.0s .. 3.0s -> TitleCard(\"ClawMotion\", crimson)\n"
        "  }\n"
        "\n"
        "  track outro {\n"
        "    at 2.6s .. 6.0s -> TitleCard(\"Built in C.\")\n"
        "      transition crossfade(0.4s)\n"
        "  }\n"
        "}\n";

    char p[CM_MAX_PATH];
    cm_path_join(p, sizeof(p), dir, "palette.cm");
    if (!cm_file_exists(p) && !cm_write_file(p, palette_cm, strlen(palette_cm))) return false;
    cm_path_join(p, sizeof(p), dir, "title.cm");
    if (!cm_file_exists(p) && !cm_write_file(p, title_cm, strlen(title_cm))) return false;
    cm_path_join(p, sizeof(p), dir, "main.cm");
    if (!cm_file_exists(p) && !cm_write_file(p, main_cm, strlen(main_cm))) return false;

    return true;
}
