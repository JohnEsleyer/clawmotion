#include "core/parser.h"
#include "core/lexer.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    CMLexer     lx;
    CMToken     cur;
    CMToken     next;
    CMDiagList *diags;
    const char *file;
} CMParser;

static void advance(CMParser *p) {
    p->cur  = p->next;
    p->next = cm_lexer_next(&p->lx);
}

static bool check(const CMParser *p, CMTokenKind k) {
    return p->cur.kind == k;
}

static bool match(CMParser *p, CMTokenKind k) {
    if (check(p, k)) {
        advance(p);
        return true;
    }
    return false;
}

static bool expect(CMParser *p, CMTokenKind k, const char *what) {
    if (check(p, k)) {
        advance(p);
        return true;
    }
    if (p->diags) {
        diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                 "expected %s, got %s", what, cm_token_kind_name(p->cur.kind));
    }
    return false;
}

static char *tok_unquote(const CMToken *t) {
    if (t->len < 2) return cm_strdup("");
    const char *s = t->start + 1;
    size_t raw_len = t->len - 2;
    char *out = (char *)malloc(raw_len + 1);
    size_t j = 0;
    for (size_t i = 0; i < raw_len; i++) {
        if (s[i] == '\\' && i + 1 < raw_len) {
            i++;
            switch (s[i]) {
                case 'n': out[j++] = '\n'; break;
                case 't': out[j++] = '\t'; break;
                case '"': out[j++] = '"';  break;
                case '\\': out[j++] = '\\'; break;
                default: out[j++] = s[i]; break;
            }
        } else {
            out[j++] = s[i];
        }
    }
    out[j] = '\0';
    return out;
}

static bool is_ident_or_kw(CMTokenKind k) {
    return k == TOK_IDENT || (k >= TOK_KW_IMPORT && k <= TOK_KW_FALSE);
}

static CMExpr *parse_expr(CMParser *p);

static CMExpr *parse_expr(CMParser *p) {
    CMToken t = p->cur;

    if (t.kind == TOK_MINUS) {
        advance(p);
        CMExpr *inner = parse_expr(p);
        if (!inner) return NULL;
        if (inner->kind == EXPR_NUMBER || inner->kind == EXPR_PX ||
            inner->kind == EXPR_PERCENT || inner->kind == EXPR_TIME) {
            inner->num = -inner->num;
        }
        return inner;
    }

    if (t.kind == TOK_NUMBER) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_NUMBER, t.line, t.col);
        e->num = t.num;
        return e;
    }
    if (t.kind == TOK_PX) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_PX, t.line, t.col);
        e->num = t.num;
        return e;
    }
    if (t.kind == TOK_PERCENT) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_PERCENT, t.line, t.col);
        e->num = t.num;
        return e;
    }
    if (t.kind == TOK_TIME) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_TIME, t.line, t.col);
        e->num = t.num;
        return e;
    }
    if (t.kind == TOK_SIZE) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_SIZE, t.line, t.col);
        e->w = t.w;
        e->h = t.h;
        return e;
    }
    if (t.kind == TOK_COLOR) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_COLOR, t.line, t.col);
        char buf[32];
        size_t n = t.len < sizeof(buf) - 1 ? t.len : sizeof(buf) - 1;
        memcpy(buf, t.start, n);
        buf[n] = '\0';
        cm_parse_hex_color(buf, &e->color);
        return e;
    }
    if (t.kind == TOK_STRING) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_STRING, t.line, t.col);
        e->str = tok_unquote(&t);
        return e;
    }
    if (t.kind == TOK_KW_TRUE || t.kind == TOK_KW_FALSE) {
        advance(p);
        CMExpr *e = cm_expr_new(EXPR_BOOL, t.line, t.col);
        e->bval = (t.kind == TOK_KW_TRUE);
        return e;
    }
    if (t.kind == TOK_LPAREN) {
        advance(p);
        CMExpr *first = parse_expr(p);
        if (match(p, TOK_COMMA)) {
            CMExpr *second = parse_expr(p);
            expect(p, TOK_RPAREN, "')'");
            CMExpr *vec = cm_expr_new(EXPR_VEC2, t.line, t.col);
            vec->x = first;
            vec->y = second;
            return vec;
        }
        expect(p, TOK_RPAREN, "')'");
        return first;
    }
    if (is_ident_or_kw(t.kind)) {
        advance(p);
        char *name = cm_strndup(t.start, t.len);
        if (match(p, TOK_LPAREN)) {
            CMExpr *call = cm_expr_new(EXPR_CALL, t.line, t.col);
            call->str = name;
            while (!check(p, TOK_RPAREN) && !check(p, TOK_EOF)) {
                char *arg_name = NULL;
                if (is_ident_or_kw(p->cur.kind) && p->next.kind == TOK_COLON) {
                    arg_name = cm_strndup(p->cur.start, p->cur.len);
                    advance(p);
                    advance(p);
                }
                CMExpr *val = parse_expr(p);
                call->args = (CMCallArg *)realloc(call->args,
                                (call->arg_count + 1) * sizeof(CMCallArg));
                call->args[call->arg_count].name  = arg_name;
                call->args[call->arg_count].value = val;
                call->arg_count++;
                if (!match(p, TOK_COMMA)) break;
            }
            expect(p, TOK_RPAREN, "')'");
            return call;
        }
        CMExpr *id = cm_expr_new(EXPR_IDENT, t.line, t.col);
        id->str = name;
        return id;
    }

    if (p->diags) {
        diag_add(p->diags, p->file, t.line, t.col, true,
                 "unexpected token %s in expression", cm_token_kind_name(t.kind));
    }
    advance(p);
    return NULL;
}

static void parse_import(CMParser *p, CMModule *mod) {
    int line = p->cur.line, col = p->cur.col;
    expect(p, TOK_KW_IMPORT, "'import'");
    CMImportDecl im;
    memset(&im, 0, sizeof(im));
    im.line = line;
    im.col  = col;

    expect(p, TOK_LBRACE, "'{'");
    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
        if (!check(p, TOK_IDENT)) {
            if (p->diags) {
                diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                         "expected imported symbol name");
            }
            break;
        }
        im.names = (char **)realloc(im.names, (im.name_count + 1) * sizeof(char *));
        im.names[im.name_count++] = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
        if (!match(p, TOK_COMMA)) break;
    }
    expect(p, TOK_RBRACE, "'}'");
    expect(p, TOK_KW_FROM, "'from'");
    if (check(p, TOK_STRING)) {
        im.from_path = tok_unquote(&p->cur);
        advance(p);
    } else {
        if (p->diags) {
            diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                     "expected module path string after 'from'");
        }
        im.from_path = cm_strdup("");
    }
    match(p, TOK_SEMI);

    mod->imports = (CMImportDecl *)realloc(mod->imports,
                        (mod->import_count + 1) * sizeof(CMImportDecl));
    mod->imports[mod->import_count++] = im;
}

static void parse_output(CMParser *p, CMModule *mod) {
    expect(p, TOK_KW_OUTPUT, "'output'");
    expect(p, TOK_LBRACE, "'{'");
    mod->output.present = true;
    if (mod->output.width <= 0)  mod->output.width  = 1920;
    if (mod->output.height <= 0) mod->output.height = 1080;
    if (mod->output.fps <= 0)    mod->output.fps    = 60;
    if (!mod->output.format[0])  cm_strcopy(mod->output.format, sizeof(mod->output.format), "mp4");

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
        if (!is_ident_or_kw(p->cur.kind)) {
            if (p->diags) {
                diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                         "expected property name in output block");
            }
            advance(p);
            continue;
        }
        char *key = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
        expect(p, TOK_COLON, "':'");
        CMExpr *val = parse_expr(p);
        if (val) {
            if (strcmp(key, "size") == 0 && val->kind == EXPR_SIZE) {
                mod->output.width  = val->w;
                mod->output.height = val->h;
            } else if (strcmp(key, "fps") == 0 && val->kind == EXPR_NUMBER) {
                mod->output.fps = (int)val->num;
            } else if (strcmp(key, "format") == 0 &&
                       (val->kind == EXPR_IDENT || val->kind == EXPR_STRING) && val->str) {
                cm_strcopy(mod->output.format, sizeof(mod->output.format), val->str);
            }
            cm_expr_free(val);
        }
        free(key);
        match(p, TOK_COMMA);
        match(p, TOK_SEMI);
    }
    expect(p, TOK_RBRACE, "'}'");
}

static void parse_const(CMParser *p, CMModule *mod, bool exported) {
    int line = p->cur.line, col = p->cur.col;
    expect(p, TOK_KW_CONST, "'const'");
    CMConstDecl c;
    memset(&c, 0, sizeof(c));
    c.exported = exported;
    c.line     = line;
    c.col      = col;

    if (check(p, TOK_IDENT)) {
        c.name = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
    } else {
        if (p->diags) {
            diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                     "expected constant name");
        }
        c.name = cm_strdup("<unnamed>");
    }
    expect(p, TOK_EQ, "'='");
    c.value = parse_expr(p);
    match(p, TOK_SEMI);

    mod->consts = (CMConstDecl *)realloc(mod->consts,
                        (mod->const_count + 1) * sizeof(CMConstDecl));
    mod->consts[mod->const_count++] = c;
}

static void parse_layer(CMParser *p, CMComp *comp) {
    int line = p->cur.line, col = p->cur.col;
    expect(p, TOK_KW_LAYER, "'layer'");
    CMLayer ly;
    memset(&ly, 0, sizeof(ly));
    ly.line = line;
    ly.col  = col;

    if (check(p, TOK_IDENT)) {
        ly.name = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
    } else {
        ly.name = cm_strdup("layer");
    }
    expect(p, TOK_EQ, "'='");
    if (check(p, TOK_IDENT)) {
        ly.kind = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
    } else {
        ly.kind = cm_strdup("Rect");
    }
    if (match(p, TOK_LPAREN)) {
        while (!check(p, TOK_RPAREN) && !check(p, TOK_EOF)) {
            CMExpr *arg = parse_expr(p);
            if (arg) {
                ly.args = (CMExpr **)realloc(ly.args, (ly.arg_count + 1) * sizeof(CMExpr *));
                ly.args[ly.arg_count++] = arg;
            }
            if (!match(p, TOK_COMMA)) break;
        }
        expect(p, TOK_RPAREN, "')'");
    }
    if (match(p, TOK_LBRACE)) {
        while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
            if (!is_ident_or_kw(p->cur.kind)) {
                if (p->diags) {
                    diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                             "expected layer property name");
                }
                advance(p);
                continue;
            }
            CMProp prop;
            memset(&prop, 0, sizeof(prop));
            prop.line = p->cur.line;
            prop.col  = p->cur.col;
            prop.key  = cm_strndup(p->cur.start, p->cur.len);
            advance(p);
            expect(p, TOK_COLON, "':'");
            prop.from = parse_expr(p);

            if (match(p, TOK_ARROW)) {
                prop.animated = true;
                while (true) {
                    char *easing = NULL;
                    double dur = 0.5;
                    if (is_ident_or_kw(p->cur.kind) && p->next.kind == TOK_LPAREN) {
                        easing = cm_strndup(p->cur.start, p->cur.len);
                        advance(p);
                        advance(p);
                        if (check(p, TOK_TIME) || check(p, TOK_NUMBER)) {
                            dur = p->cur.num;
                            advance(p);
                        }
                        expect(p, TOK_RPAREN, "')'");
                    } else {
                        easing = cm_strdup("linear");
                        dur    = 0.5;
                    }
                    CMExpr *to = parse_expr(p);
                    prop.keys = (CMKey *)realloc(prop.keys,
                                    (prop.key_count + 1) * sizeof(CMKey));
                    prop.keys[prop.key_count].easing = easing;
                    prop.keys[prop.key_count].dur    = dur;
                    prop.keys[prop.key_count].to     = to;
                    prop.key_count++;
                    if (!match(p, TOK_ARROW)) break;
                }
                if (prop.key_count > 0) {
                    prop.easing = prop.keys[0].easing;
                    prop.dur    = prop.keys[0].dur;
                    prop.to     = prop.keys[0].to;
                }
            }
            match(p, TOK_COMMA);
            match(p, TOK_SEMI);

            ly.props = (CMProp *)realloc(ly.props, (ly.prop_count + 1) * sizeof(CMProp));
            ly.props[ly.prop_count++] = prop;
        }
        expect(p, TOK_RBRACE, "'}'");
    }

    comp->layers = (CMLayer *)realloc(comp->layers, (comp->layer_count + 1) * sizeof(CMLayer));
    comp->layers[comp->layer_count++] = ly;
}

static void parse_track(CMParser *p, CMComp *comp) {
    int line = p->cur.line, col = p->cur.col;
    expect(p, TOK_KW_TRACK, "'track'");
    CMTrack tr;
    memset(&tr, 0, sizeof(tr));
    tr.line = line;
    tr.col  = col;

    if (check(p, TOK_IDENT)) {
        tr.name = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
    } else {
        tr.name = cm_strdup("track");
    }

    expect(p, TOK_LBRACE, "'{'");
    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
        if (!check(p, TOK_KW_AT)) {
            if (p->diags) {
                diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                         "expected 'at' clip entry inside track '%s'", tr.name);
            }
            advance(p);
            continue;
        }
        CMClip cl;
        memset(&cl, 0, sizeof(cl));
        cl.line = p->cur.line;
        cl.col  = p->cur.col;
        advance(p); /* at */

        if (check(p, TOK_TIME) || check(p, TOK_NUMBER)) {
            cl.start = p->cur.num;
            advance(p);
        }
        expect(p, TOK_DOTDOT, "'..'");
        if (check(p, TOK_TIME) || check(p, TOK_NUMBER)) {
            cl.end = p->cur.num;
            advance(p);
        }
        expect(p, TOK_ARROW, "'->'");

        if (check(p, TOK_IDENT)) {
            cl.comp_name = cm_strndup(p->cur.start, p->cur.len);
            advance(p);
        } else {
            cl.comp_name = cm_strdup("");
        }

        if (match(p, TOK_LPAREN)) {
            while (!check(p, TOK_RPAREN) && !check(p, TOK_EOF)) {
                CMExpr *arg = parse_expr(p);
                if (arg) {
                    cl.args = (CMExpr **)realloc(cl.args, (cl.arg_count + 1) * sizeof(CMExpr *));
                    cl.args[cl.arg_count++] = arg;
                }
                if (!match(p, TOK_COMMA)) break;
            }
            expect(p, TOK_RPAREN, "')'");
        }

        if (match(p, TOK_KW_TRANSITION)) {
            cl.has_transition = true;
            if (check(p, TOK_IDENT)) {
                cl.trans_name = cm_strndup(p->cur.start, p->cur.len);
                advance(p);
            } else {
                cl.trans_name = cm_strdup("crossfade");
            }
            if (match(p, TOK_LPAREN)) {
                if (check(p, TOK_TIME) || check(p, TOK_NUMBER)) {
                    cl.trans_dur = p->cur.num;
                    advance(p);
                }
                expect(p, TOK_RPAREN, "')'");
            }
        }
        match(p, TOK_SEMI);

        tr.clips = (CMClip *)realloc(tr.clips, (tr.clip_count + 1) * sizeof(CMClip));
        tr.clips[tr.clip_count++] = cl;
    }
    expect(p, TOK_RBRACE, "'}'");

    comp->tracks = (CMTrack *)realloc(comp->tracks, (comp->track_count + 1) * sizeof(CMTrack));
    comp->tracks[comp->track_count++] = tr;
}

static void parse_comp(CMParser *p, CMModule *mod, bool exported) {
    int line = p->cur.line, col = p->cur.col;
    expect(p, TOK_KW_COMP, "'comp'");
    CMComp comp;
    memset(&comp, 0, sizeof(comp));
    comp.exported = exported;
    comp.line     = line;
    comp.col      = col;
    comp.duration = 3.0;

    if (check(p, TOK_IDENT)) {
        comp.name = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
    } else {
        comp.name = cm_strdup("<unnamed>");
    }

    expect(p, TOK_LPAREN, "'('");
    while (!check(p, TOK_RPAREN) && !check(p, TOK_EOF)) {
        if (!check(p, TOK_IDENT)) break;
        CMParam pr;
        pr.name = cm_strndup(p->cur.start, p->cur.len);
        advance(p);
        if (match(p, TOK_COLON) && check(p, TOK_IDENT)) {
            pr.type_name = cm_strndup(p->cur.start, p->cur.len);
            advance(p);
        } else {
            pr.type_name = cm_strdup("any");
        }
        comp.params = (CMParam *)realloc(comp.params, (comp.param_count + 1) * sizeof(CMParam));
        comp.params[comp.param_count++] = pr;
        if (!match(p, TOK_COMMA)) break;
    }
    expect(p, TOK_RPAREN, "')'");

    expect(p, TOK_LBRACE, "'{'");
    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
        if (match(p, TOK_KW_DURATION)) {
            if (check(p, TOK_TIME) || check(p, TOK_NUMBER)) {
                comp.duration     = p->cur.num;
                comp.has_duration = true;
                advance(p);
            } else if (p->diags) {
                diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                         "expected duration time literal (e.g. 6.0s)");
            }
            match(p, TOK_SEMI);
        } else if (check(p, TOK_KW_LAYER)) {
            parse_layer(p, &comp);
        } else if (check(p, TOK_KW_TRACK)) {
            parse_track(p, &comp);
        } else if (is_ident_or_kw(p->cur.kind) && p->next.kind == TOK_COLON) {
            char *key = cm_strndup(p->cur.start, p->cur.len);
            advance(p);
            advance(p);
            CMExpr *val = parse_expr(p);
            if (strcmp(key, "background") == 0) {
                cm_expr_free(comp.background);
                comp.background = val;
            } else {
                cm_expr_free(val);
            }
            free(key);
            match(p, TOK_SEMI);
        } else {
            if (p->diags) {
                diag_add(p->diags, p->file, p->cur.line, p->cur.col, true,
                         "unexpected %s inside comp '%s'",
                         cm_token_kind_name(p->cur.kind), comp.name);
            }
            advance(p);
        }
    }
    expect(p, TOK_RBRACE, "'}'");

    mod->comps = (CMComp *)realloc(mod->comps, (mod->comp_count + 1) * sizeof(CMComp));
    mod->comps[mod->comp_count++] = comp;
}

CMModule *cm_parse_module(const char *path, const char *src, CMDiagList *diags) {
    CMModule *mod = (CMModule *)calloc(1, sizeof(CMModule));
    mod->path = cm_strdup(path ? path : "<input>");

    CMParser p;
    memset(&p, 0, sizeof(p));
    p.diags = diags;
    p.file  = mod->path;
    cm_lexer_init(&p.lx, mod->path, src ? src : "", diags);
    p.cur  = cm_lexer_next(&p.lx);
    p.next = cm_lexer_next(&p.lx);

    while (!check(&p, TOK_EOF)) {
        if (check(&p, TOK_KW_IMPORT)) {
            parse_import(&p, mod);
        } else if (check(&p, TOK_KW_OUTPUT)) {
            parse_output(&p, mod);
        } else if (match(&p, TOK_KW_EXPORT)) {
            if (check(&p, TOK_KW_CONST)) {
                parse_const(&p, mod, true);
            } else if (check(&p, TOK_KW_COMP)) {
                parse_comp(&p, mod, true);
            } else {
                if (diags) {
                    diag_add(diags, mod->path, p.cur.line, p.cur.col, true,
                             "expected 'const' or 'comp' after 'export'");
                }
                advance(&p);
            }
        } else if (check(&p, TOK_KW_CONST)) {
            parse_const(&p, mod, false);
        } else if (check(&p, TOK_KW_COMP)) {
            parse_comp(&p, mod, false);
        } else {
            if (diags) {
                diag_add(diags, mod->path, p.cur.line, p.cur.col, true,
                         "unexpected top-level token %s", cm_token_kind_name(p.cur.kind));
            }
            advance(&p);
        }
    }

    return mod;
}
