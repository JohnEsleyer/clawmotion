#ifndef CLAWMOTION_AST_H
#define CLAWMOTION_AST_H

#include "core/common.h"

typedef enum {
    EXPR_NUMBER,
    EXPR_PX,
    EXPR_PERCENT,
    EXPR_TIME,
    EXPR_SIZE,
    EXPR_COLOR,
    EXPR_STRING,
    EXPR_BOOL,
    EXPR_IDENT,
    EXPR_VEC2,
    EXPR_CALL
} CMExprKind;

typedef struct CMExpr CMExpr;

typedef struct {
    char   *name;   /* optional named arg label (e.g. weight: 700) */
    CMExpr *value;
} CMCallArg;

struct CMExpr {
    CMExprKind kind;
    int        line, col;
    double     num;
    int        w, h;
    CMColor    color;
    bool       bval;
    char      *str;     /* EXPR_STRING, EXPR_IDENT, EXPR_CALL callee name */
    CMExpr    *x, *y;   /* EXPR_VEC2 */
    CMCallArg *args;    /* EXPR_CALL */
    size_t     arg_count;
};

typedef struct {
    char   *easing;     /* ease_out, cubic, linear, ease_in, ease_in_out */
    double  dur;        /* seconds */
    CMExpr *to;
} CMKey;

typedef struct {
    char   *key;
    CMExpr *from;
    bool    animated;
    char   *easing;     /* ease_out, cubic, linear, ease_in, ease_in_out */
    double  dur;        /* seconds */
    CMExpr *to;
    CMKey  *keys;       /* multi-keyframe segments (animated props only) */
    size_t  key_count;
    int     line, col;
} CMProp;

typedef struct {
    char   *name;
    char   *kind;       /* Text, Rect, Circle, ... */
    CMExpr **args;
    size_t  arg_count;
    CMProp *props;
    size_t  prop_count;
    int     line, col;
} CMLayer;

typedef struct {
    double   start;
    double   end;
    char    *comp_name;
    CMExpr **args;
    size_t   arg_count;
    bool     has_transition;
    char    *trans_name;
    double   trans_dur;
    int      line, col;
} CMClip;

typedef struct {
    char   *name;
    CMClip *clips;
    size_t  clip_count;
    int     line, col;
} CMTrack;

typedef struct {
    char *name;
    char *type_name;
} CMParam;

typedef struct {
    bool     exported;
    char    *name;
    CMParam *params;
    size_t   param_count;
    bool     has_duration;
    double   duration;
    CMExpr  *background;
    CMLayer *layers;
    size_t   layer_count;
    CMTrack *tracks;
    size_t   track_count;
    int      line, col;
} CMComp;

typedef struct {
    bool    exported;
    char   *name;
    CMExpr *value;
    int     line, col;
} CMConstDecl;

typedef struct {
    char  **names;
    size_t  name_count;
    char   *from_path;
    int     line, col;
} CMImportDecl;

typedef struct {
    bool   present;
    int    width;
    int    height;
    int    fps;
    char   format[32];
} CMOutputCfg;

typedef struct {
    char         *path;
    CMImportDecl *imports;
    size_t        import_count;
    CMConstDecl  *consts;
    size_t        const_count;
    CMOutputCfg   output;
    CMComp       *comps;
    size_t        comp_count;
} CMModule;

CMExpr *cm_expr_new(CMExprKind kind, int line, int col);
void    cm_expr_free(CMExpr *e);
void    cm_module_free(CMModule *m);
void    cm_module_dump_ast(const CMModule *m, StrBuf *out);

#endif
