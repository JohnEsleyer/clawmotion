#ifndef CLAWMOTION_FS_TREE_H
#define CLAWMOTION_FS_TREE_H

#include "core/common.h"

typedef struct CMFileNode {
    char               name[256];
    char               path[CM_MAX_PATH];
    bool               is_dir;
    bool               is_expanded;
    int                depth;
    struct CMFileNode **children;
    size_t             child_count;
} CMFileNode;

typedef struct {
    CMFileNode **items;
    size_t       count;
    size_t       cap;
    char         root_dir[CM_MAX_PATH];
    CMFileNode  *root;
    bool         show_hidden;
} CMFileTree;

void cm_ftree_init(CMFileTree *ft, const char *root_dir);
void cm_ftree_free(CMFileTree *ft);
void cm_ftree_refresh(CMFileTree *ft);
void cm_ftree_toggle_expand(CMFileTree *ft, CMFileNode *node);
void cm_ftree_set_expanded(CMFileTree *ft, const char *path, bool expanded);
void cm_ftree_rebuild_flat(CMFileTree *ft);
CMFileNode *cm_ftree_get(const CMFileTree *ft, size_t idx);
CMFileNode *cm_ftree_find_by_path(const CMFileTree *ft, const char *path);
const char *cm_ftree_target_dir(const CMFileTree *ft, size_t selected_idx);

#endif
