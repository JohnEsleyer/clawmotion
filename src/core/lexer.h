#ifndef CLAWMOTION_LEXER_H
#define CLAWMOTION_LEXER_H

#include "core/common.h"

typedef enum {
    TOK_EOF = 0,
    TOK_ERROR,

    TOK_IDENT,
    TOK_STRING,
    TOK_COLOR,      /* #RGB, #RRGGBB, #RRGGBBAA */
    TOK_SIZE,       /* 1920x1080 */
    TOK_TIME,       /* 3.0s, 400ms */
    TOK_PX,         /* 96px */
    TOK_PERCENT,    /* 100% */
    TOK_NUMBER,     /* 60, 0.5, 700 */

    /* Keywords */
    TOK_KW_IMPORT,
    TOK_KW_FROM,
    TOK_KW_EXPORT,
    TOK_KW_CONST,
    TOK_KW_OUTPUT,
    TOK_KW_COMP,
    TOK_KW_DURATION,
    TOK_KW_TRACK,
    TOK_KW_AT,
    TOK_KW_TRANSITION,
    TOK_KW_LAYER,
    TOK_KW_TRUE,
    TOK_KW_FALSE,

    /* Punctuation */
    TOK_LBRACE,     /* { */
    TOK_RBRACE,     /* } */
    TOK_LPAREN,     /* ( */
    TOK_RPAREN,     /* ) */
    TOK_LBRACKET,   /* [ */
    TOK_RBRACKET,   /* ] */
    TOK_COMMA,      /* , */
    TOK_COLON,      /* : */
    TOK_SEMI,       /* ; */
    TOK_EQ,         /* = */
    TOK_ARROW,      /* -> */
    TOK_DOTDOT,     /* .. */
    TOK_DOT,        /* . */
    TOK_PLUS,       /* + */
    TOK_MINUS,      /* - */
    TOK_STAR,       /* * */
    TOK_SLASH       /* / */
} CMTokenKind;

typedef struct {
    CMTokenKind kind;
    const char *start;
    size_t      len;
    int         line;
    int         col;
    double      num;
    int         w, h;       /* for TOK_SIZE */
} CMToken;

typedef struct {
    const char *file;
    const char *src;
    const char *pos;
    int         line;
    int         col;
    CMDiagList *diags;
} CMLexer;

void cm_lexer_init(CMLexer *lx, const char *file, const char *src, CMDiagList *diags);
CMToken cm_lexer_next(CMLexer *lx);
const char *cm_token_kind_name(CMTokenKind kind);

#endif
