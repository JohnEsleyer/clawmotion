#include "core/ast.h"

#include <stdlib.h>

CMExpr *cm_expr_new(CMExprKind kind, int line, int col) {
    CMExpr *e = (CMExpr *)calloc(1, sizeof(CMExpr));
    if (!e) return NULL;
    e->kind = kind;
    e->line = line;
    e->col  = col;
    return e;
}

void cm_expr_free(CMExpr *e) {
    if (!e) return;
    free(e->str);
    cm_expr_free(e->x);
    cm_expr_free(e->y);
    for (size_t i = 0; i < e->arg_count; i++) {
        free(e->args[i].name);
        cm_expr_free(e->args[i].value);
    }
    free(e->args);
    free(e);
}

static void prop_free(CMProp *p) {
    free(p->key);
    cm_expr_free(p->from);
    if (p->keys) {
        for (size_t i = 0; i < p->key_count; i++) {
            free(p->keys[i].easing);
            cm_expr_free(p->keys[i].to);
        }
        free(p->keys);
    } else {
        free(p->easing);
        cm_expr_free(p->to);
    }
}

static void layer_free(CMLayer *l) {
    free(l->name);
    free(l->kind);
    for (size_t i = 0; i < l->arg_count; i++) cm_expr_free(l->args[i]);
    free(l->args);
    for (size_t i = 0; i < l->prop_count; i++) prop_free(&l->props[i]);
    free(l->props);
}

static void clip_free(CMClip *c) {
    free(c->comp_name);
    for (size_t i = 0; i < c->arg_count; i++) cm_expr_free(c->args[i]);
    free(c->args);
    free(c->trans_name);
}

static void track_free(CMTrack *t) {
    free(t->name);
    for (size_t i = 0; i < t->clip_count; i++) clip_free(&t->clips[i]);
    free(t->clips);
}

static void comp_free(CMComp *c) {
    free(c->name);
    for (size_t i = 0; i < c->param_count; i++) {
        free(c->params[i].name);
        free(c->params[i].type_name);
    }
    free(c->params);
    cm_expr_free(c->background);
    for (size_t i = 0; i < c->layer_count; i++) layer_free(&c->layers[i]);
    free(c->layers);
    for (size_t i = 0; i < c->track_count; i++) track_free(&c->tracks[i]);
    free(c->tracks);
}

void cm_module_free(CMModule *m) {
    if (!m) return;
    free(m->path);
    for (size_t i = 0; i < m->import_count; i++) {
        for (size_t j = 0; j < m->imports[i].name_count; j++) {
            free(m->imports[i].names[j]);
        }
        free(m->imports[i].names);
        free(m->imports[i].from_path);
    }
    free(m->imports);
    for (size_t i = 0; i < m->const_count; i++) {
        free(m->consts[i].name);
        cm_expr_free(m->consts[i].value);
    }
    free(m->consts);
    for (size_t i = 0; i < m->comp_count; i++) {
        comp_free(&m->comps[i]);
    }
    free(m->comps);
    free(m);
}

static void dump_expr(const CMExpr *e, StrBuf *out) {
    if (!e) {
        sb_append(out, "<null>");
        return;
    }
    switch (e->kind) {
        case EXPR_NUMBER:  sb_appendf(out, "%.2f", e->num); break;
        case EXPR_PX:      sb_appendf(out, "%.1fpx", e->num); break;
        case EXPR_PERCENT: sb_appendf(out, "%.1f%%", e->num); break;
        case EXPR_TIME:    sb_appendf(out, "%.2fs", e->num); break;
        case EXPR_SIZE:    sb_appendf(out, "%dx%d", e->w, e->h); break;
        case EXPR_COLOR:   sb_appendf(out, "#%02X%02X%02X", e->color.r, e->color.g, e->color.b); break;
        case EXPR_STRING:  sb_appendf(out, "\"%s\"", e->str ? e->str : ""); break;
        case EXPR_BOOL:    sb_append(out, e->bval ? "true" : "false"); break;
        case EXPR_IDENT:   sb_append(out, e->str ? e->str : ""); break;
        case EXPR_VEC2:
            sb_append(out, "(");
            dump_expr(e->x, out);
            sb_append(out, ", ");
            dump_expr(e->y, out);
            sb_append(out, ")");
            break;
        case EXPR_CALL:
            sb_appendf(out, "%s(", e->str ? e->str : "");
            for (size_t i = 0; i < e->arg_count; i++) {
                if (i > 0) sb_append(out, ", ");
                if (e->args[i].name) sb_appendf(out, "%s: ", e->args[i].name);
                dump_expr(e->args[i].value, out);
            }
            sb_append(out, ")");
            break;
    }
}

void cm_module_dump_ast(const CMModule *m, StrBuf *out) {
    if (!m) return;
    sb_appendf(out, "Module \"%s\"\n", m->path ? m->path : "<unknown>");
    for (size_t i = 0; i < m->import_count; i++) {
        const CMImportDecl *im = &m->imports[i];
        sb_append(out, "  Import { ");
        for (size_t j = 0; j < im->name_count; j++) {
            if (j > 0) sb_append(out, ", ");
            sb_append(out, im->names[j]);
        }
        sb_appendf(out, " } from \"%s\"\n", im->from_path);
    }
    if (m->output.present) {
        sb_appendf(out, "  Output %dx%d @ %dfps (%s)\n",
                   m->output.width, m->output.height, m->output.fps,
                   m->output.format[0] ? m->output.format : "mp4");
    }
    for (size_t i = 0; i < m->const_count; i++) {
        const CMConstDecl *c = &m->consts[i];
        sb_appendf(out, "  %sConst %s = ", c->exported ? "Export " : "", c->name);
        dump_expr(c->value, out);
        sb_append(out, "\n");
    }
    for (size_t i = 0; i < m->comp_count; i++) {
        const CMComp *comp = &m->comps[i];
        sb_appendf(out, "  %sComp %s(", comp->exported ? "Export " : "", comp->name);
        for (size_t p = 0; p < comp->param_count; p++) {
            if (p > 0) sb_append(out, ", ");
            sb_appendf(out, "%s: %s", comp->params[p].name, comp->params[p].type_name);
        }
        sb_appendf(out, ") duration=%.2fs\n", comp->duration);
        if (comp->background) {
            sb_append(out, "    Background: ");
            dump_expr(comp->background, out);
            sb_append(out, "\n");
        }
        for (size_t l = 0; l < comp->layer_count; l++) {
            const CMLayer *ly = &comp->layers[l];
            sb_appendf(out, "    Layer %s = %s(", ly->name, ly->kind);
            for (size_t a = 0; a < ly->arg_count; a++) {
                if (a > 0) sb_append(out, ", ");
                dump_expr(ly->args[a], out);
            }
            sb_append(out, ")\n");
            for (size_t pr = 0; pr < ly->prop_count; pr++) {
                const CMProp *p = &ly->props[pr];
                sb_appendf(out, "      %s: ", p->key);
                dump_expr(p->from, out);
                if (p->animated && p->key_count > 0) {
                    for (size_t k = 0; k < p->key_count; k++) {
                        sb_appendf(out, " -> %s(%.2fs) ",
                                   p->keys[k].easing ? p->keys[k].easing : "linear",
                                   p->keys[k].dur);
                        dump_expr(p->keys[k].to, out);
                    }
                } else if (p->animated) {
                    sb_appendf(out, " -> %s(%.2fs) ", p->easing ? p->easing : "linear", p->dur);
                    dump_expr(p->to, out);
                }
                sb_append(out, "\n");
            }
        }
        for (size_t t = 0; t < comp->track_count; t++) {
            const CMTrack *tr = &comp->tracks[t];
            sb_appendf(out, "    Track %s\n", tr->name);
            for (size_t c = 0; c < tr->clip_count; c++) {
                const CMClip *cl = &tr->clips[c];
                sb_appendf(out, "      Clip %.2fs..%.2fs -> %s(", cl->start, cl->end, cl->comp_name);
                for (size_t a = 0; a < cl->arg_count; a++) {
                    if (a > 0) sb_append(out, ", ");
                    dump_expr(cl->args[a], out);
                }
                sb_append(out, ")");
                if (cl->has_transition) {
                    sb_appendf(out, " transition %s(%.2fs)", cl->trans_name, cl->trans_dur);
                }
                sb_append(out, "\n");
            }
        }
    }
}
