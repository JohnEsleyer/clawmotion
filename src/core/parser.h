#ifndef CLAWMOTION_PARSER_H
#define CLAWMOTION_PARSER_H

#include "core/ast.h"

CMModule *cm_parse_module(const char *path, const char *src, CMDiagList *diags);

#endif
