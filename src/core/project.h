#ifndef CLAWMOTION_PROJECT_H
#define CLAWMOTION_PROJECT_H

#include "core/ast.h"

typedef struct {
    char        root_dir[CM_MAX_PATH];
    char        entry_file[CM_MAX_PATH];
    CMModule  **modules;
    size_t      module_count;
    CMOutputCfg output;
    CMComp     *main_comp;
    CMModule   *main_module;
    CMDiagList  diags;
    double      load_ms;
} CMProject;

CMProject *cm_project_load(const char *path,
                           const char *override_file,
                           const char *override_src);
void cm_project_free(CMProject *proj);

const CMConstDecl *cm_project_find_const(const CMProject *proj, const char *name);
const CMComp      *cm_project_find_comp(const CMProject *proj, const char *name);
const CMComp      *cm_project_find_comp_with_module(const CMProject *proj, const char *name,
                                                    const CMModule **out_mod);
CMColor            cm_project_resolve_color(const CMProject *proj, const CMExpr *expr,
                                            CMColor fallback);
bool cm_project_init_scaffold(const char *dir);

#endif
