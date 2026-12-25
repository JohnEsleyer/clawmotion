#include "core/lexer.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

void cm_lexer_init(CMLexer *lx, const char *file, const char *src, CMDiagList *diags) {
    lx->file  = file ? file : "<input>";
    lx->src   = src ? src : "";
    lx->pos   = lx->src;
    lx->line  = 1;
    lx->col   = 1;
    lx->diags = diags;
}

static char peek(const CMLexer *lx) {
    return *lx->pos;
}

static char peek_next(const CMLexer *lx) {
    return *lx->pos ? lx->pos[1] : '\0';
}

static char advance(CMLexer *lx) {
    char c = *lx->pos;
    if (!c) return '\0';
    lx->pos++;
    if (c == '\n') {
        lx->line++;
        lx->col = 1;
    } else {
        lx->col++;
    }
    return c;
}

static void skip_ws_and_comments(CMLexer *lx) {
    for (;;) {
        char c = peek(lx);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance(lx);
        } else if (c == '/' && peek_next(lx) == '/') {
            while (peek(lx) && peek(lx) != '\n') advance(lx);
        } else if (c == '/' && peek_next(lx) == '*') {
            int start_line = lx->line;
            int start_col  = lx->col;
            advance(lx);
            advance(lx);
            while (peek(lx) && !(peek(lx) == '*' && peek_next(lx) == '/')) {
                advance(lx);
            }
            if (peek(lx)) {
                advance(lx);
                advance(lx);
            } else if (lx->diags) {
                diag_add(lx->diags, lx->file, start_line, start_col, true,
                         "unterminated block comment");
            }
        } else {
            break;
        }
    }
}

static CMToken make_tok(CMTokenKind kind, const char *start, size_t len, int line, int col) {
    CMToken t;
    memset(&t, 0, sizeof(t));
    t.kind  = kind;
    t.start = start;
    t.len   = len;
    t.line  = line;
    t.col   = col;
    return t;
}

static CMTokenKind ident_keyword(const char *s, size_t len) {
    struct { const char *kw; CMTokenKind k; } table[] = {
        { "import",     TOK_KW_IMPORT },
        { "from",       TOK_KW_FROM },
        { "export",     TOK_KW_EXPORT },
        { "const",      TOK_KW_CONST },
        { "output",     TOK_KW_OUTPUT },
        { "comp",       TOK_KW_COMP },
        { "duration",   TOK_KW_DURATION },
        { "track",      TOK_KW_TRACK },
        { "at",         TOK_KW_AT },
        { "transition", TOK_KW_TRANSITION },
        { "layer",      TOK_KW_LAYER },
        { "true",       TOK_KW_TRUE },
        { "false",      TOK_KW_FALSE },
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        if (strlen(table[i].kw) == len && memcmp(s, table[i].kw, len) == 0) {
            return table[i].k;
        }
    }
    return TOK_IDENT;
}

CMToken cm_lexer_next(CMLexer *lx) {
    skip_ws_and_comments(lx);

    const char *start = lx->pos;
    int line = lx->line;
    int col  = lx->col;
    char c   = peek(lx);

    if (c == '\0') return make_tok(TOK_EOF, start, 0, line, col);

    /* String literal */
    if (c == '"') {
        advance(lx);
        while (peek(lx) && peek(lx) != '"') {
            if (peek(lx) == '\\' && peek_next(lx)) advance(lx);
            advance(lx);
        }
        if (peek(lx) == '"') {
            advance(lx);
            return make_tok(TOK_STRING, start, (size_t)(lx->pos - start), line, col);
        }
        if (lx->diags) diag_add(lx->diags, lx->file, line, col, true, "unterminated string literal");
        return make_tok(TOK_ERROR, start, (size_t)(lx->pos - start), line, col);
    }

    /* Hex color */
    if (c == '#') {
        advance(lx);
        while (isxdigit((unsigned char)peek(lx))) advance(lx);
        size_t len = (size_t)(lx->pos - start);
        if (len != 4 && len != 5 && len != 7 && len != 9) {
            if (lx->diags) {
                diag_add(lx->diags, lx->file, line, col, true,
                         "invalid hex color '%.*s'", (int)len, start);
            }
            return make_tok(TOK_ERROR, start, len, line, col);
        }
        return make_tok(TOK_COLOR, start, len, line, col);
    }

    /* Numbers, units, sizes (1920x1080) */
    if (isdigit((unsigned char)c)) {
        bool has_dot = false;
        while (isdigit((unsigned char)peek(lx))) advance(lx);

        /* Check WxH size token */
        if (peek(lx) == 'x' && isdigit((unsigned char)peek_next(lx))) {
            int w = atoi(start);
            advance(lx); /* skip 'x' */
            const char *hstart = lx->pos;
            while (isdigit((unsigned char)peek(lx))) advance(lx);
            int h = atoi(hstart);
            CMToken t = make_tok(TOK_SIZE, start, (size_t)(lx->pos - start), line, col);
            t.w = w;
            t.h = h;
            return t;
        }

        if (peek(lx) == '.' && isdigit((unsigned char)peek_next(lx))) {
            has_dot = true;
            advance(lx);
            while (isdigit((unsigned char)peek(lx))) advance(lx);
        }

        double val = strtod(start, NULL);
        (void)has_dot;

        if (peek(lx) == 'm' && peek_next(lx) == 's' &&
            !isalnum((unsigned char)lx->pos[2]) && lx->pos[2] != '_') {
            advance(lx);
            advance(lx);
            CMToken t = make_tok(TOK_TIME, start, (size_t)(lx->pos - start), line, col);
            t.num = val / 1000.0;
            return t;
        }
        if (peek(lx) == 's' && !isalnum((unsigned char)peek_next(lx)) && peek_next(lx) != '_') {
            advance(lx);
            CMToken t = make_tok(TOK_TIME, start, (size_t)(lx->pos - start), line, col);
            t.num = val;
            return t;
        }
        if (peek(lx) == 'p' && peek_next(lx) == 'x' &&
            !isalnum((unsigned char)lx->pos[2]) && lx->pos[2] != '_') {
            advance(lx);
            advance(lx);
            CMToken t = make_tok(TOK_PX, start, (size_t)(lx->pos - start), line, col);
            t.num = val;
            return t;
        }
        if (peek(lx) == 'f' && peek_next(lx) == 'p' && lx->pos[2] == 's' &&
            !isalnum((unsigned char)lx->pos[3]) && lx->pos[3] != '_') {
            advance(lx);
            advance(lx);
            advance(lx);
            CMToken t = make_tok(TOK_NUMBER, start, (size_t)(lx->pos - start), line, col);
            t.num = val;
            return t;
        }
        if (peek(lx) == '%') {
            advance(lx);
            CMToken t = make_tok(TOK_PERCENT, start, (size_t)(lx->pos - start), line, col);
            t.num = val;
            return t;
        }

        CMToken t = make_tok(TOK_NUMBER, start, (size_t)(lx->pos - start), line, col);
        t.num = val;
        return t;
    }

    /* Identifier / Keyword */
    if (isalpha((unsigned char)c) || c == '_') {
        while (isalnum((unsigned char)peek(lx)) || peek(lx) == '_') advance(lx);
        size_t len = (size_t)(lx->pos - start);
        return make_tok(ident_keyword(start, len), start, len, line, col);
    }

    /* Multi-char punctuation */
    advance(lx);
    if (c == '-' && peek(lx) == '>') {
        advance(lx);
        return make_tok(TOK_ARROW, start, 2, line, col);
    }
    if (c == '.' && peek(lx) == '.') {
        advance(lx);
        return make_tok(TOK_DOTDOT, start, 2, line, col);
    }

    switch (c) {
        case '{': return make_tok(TOK_LBRACE, start, 1, line, col);
        case '}': return make_tok(TOK_RBRACE, start, 1, line, col);
        case '(': return make_tok(TOK_LPAREN, start, 1, line, col);
        case ')': return make_tok(TOK_RPAREN, start, 1, line, col);
        case '[': return make_tok(TOK_LBRACKET, start, 1, line, col);
        case ']': return make_tok(TOK_RBRACKET, start, 1, line, col);
        case ',': return make_tok(TOK_COMMA, start, 1, line, col);
        case ':': return make_tok(TOK_COLON, start, 1, line, col);
        case ';': return make_tok(TOK_SEMI, start, 1, line, col);
        case '=': return make_tok(TOK_EQ, start, 1, line, col);
        case '.': return make_tok(TOK_DOT, start, 1, line, col);
        case '+': return make_tok(TOK_PLUS, start, 1, line, col);
        case '-': return make_tok(TOK_MINUS, start, 1, line, col);
        case '*': return make_tok(TOK_STAR, start, 1, line, col);
        case '/': return make_tok(TOK_SLASH, start, 1, line, col);
        default:
            if (lx->diags) {
                diag_add(lx->diags, lx->file, line, col, true,
                         "unexpected character '%c'", c);
            }
            return make_tok(TOK_ERROR, start, 1, line, col);
    }
}

const char *cm_token_kind_name(CMTokenKind kind) {
    switch (kind) {
        case TOK_EOF:           return "end of file";
        case TOK_ERROR:         return "error";
        case TOK_IDENT:         return "identifier";
        case TOK_STRING:        return "string";
        case TOK_COLOR:         return "color";
        case TOK_SIZE:          return "size";
        case TOK_TIME:          return "time";
        case TOK_PX:            return "px";
        case TOK_PERCENT:       return "percent";
        case TOK_NUMBER:        return "number";
        case TOK_KW_IMPORT:     return "import";
        case TOK_KW_FROM:       return "from";
        case TOK_KW_EXPORT:     return "export";
        case TOK_KW_CONST:      return "const";
        case TOK_KW_OUTPUT:     return "output";
        case TOK_KW_COMP:       return "comp";
        case TOK_KW_DURATION:   return "duration";
        case TOK_KW_TRACK:      return "track";
        case TOK_KW_AT:         return "at";
        case TOK_KW_TRANSITION: return "transition";
        case TOK_KW_LAYER:      return "layer";
        case TOK_KW_TRUE:       return "true";
        case TOK_KW_FALSE:      return "false";
        case TOK_LBRACE:        return "{";
        case TOK_RBRACE:        return "}";
        case TOK_LPAREN:        return "(";
        case TOK_RPAREN:        return ")";
        case TOK_LBRACKET:      return "[";
        case TOK_RBRACKET:      return "]";
        case TOK_COMMA:         return ",";
        case TOK_COLON:         return ":";
        case TOK_SEMI:          return ";";
        case TOK_EQ:            return "=";
        case TOK_ARROW:         return "->";
        case TOK_DOTDOT:        return "..";
        case TOK_DOT:           return ".";
        case TOK_PLUS:          return "+";
        case TOK_MINUS:         return "-";
        case TOK_STAR:          return "*";
        case TOK_SLASH:         return "/";
        default:                return "token";
    }
}
