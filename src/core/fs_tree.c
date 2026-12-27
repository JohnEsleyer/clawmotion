#include "core/fs_tree.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>

static void node_free(CMFileNode *n) {
    if (!n) return;
    for (size_t i = 0; i < n->child_count; i++) node_free(n->children[i]);
    free(n->children);
    free(n);
}

static int cmp_nodes(const void *a, const void *b) {
    const CMFileNode *na = *(const CMFileNode *const *)a;
    const CMFileNode *nb = *(const CMFileNode *const *)b;
    if (na->is_dir != nb->is_dir) return na->is_dir ? -1 : 1;
    return cm_strcasecmp(na->name, nb->name);
}

static bool is_path_expanded(const CMFileNode *old_root, const char *path) {
    if (!old_root) return false;
    if (strcmp(old_root->path, path) == 0) return old_root->is_expanded;
    for (size_t i = 0; i < old_root->child_count; i++) {
        if (old_root->children[i]->is_dir &&
            is_path_expanded(old_root->children[i], path)) {
            return true;
        }
    }
    return false;
}

static CMFileNode *scan_dir(const char *path, const char *name, int depth,
                            bool show_hidden, const CMFileNode *old_root) {
    CMFileNode *node = (CMFileNode *)calloc(1, sizeof(CMFileNode));
    cm_strcopy(node->name, sizeof(node->name), name);
    cm_strcopy(node->path, sizeof(node->path), path);
    node->is_dir      = true;
    node->depth       = depth;
    node->is_expanded = (!old_root && depth == 0) ? true : is_path_expanded(old_root, path);

    DIR *dir = opendir(path);
    if (!dir) return node;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (!show_hidden && ent->d_name[0] == '.') continue;

        char child_path[CM_MAX_PATH];
        cm_path_join(child_path, sizeof(child_path), path, ent->d_name);
        bool is_dir = cm_is_dir(child_path);

        CMFileNode *child;
        if (is_dir && depth < 12) {
            child = scan_dir(child_path, ent->d_name, depth + 1, show_hidden, old_root);
        } else {
            child = (CMFileNode *)calloc(1, sizeof(CMFileNode));
            cm_strcopy(child->name, sizeof(child->name), ent->d_name);
            cm_strcopy(child->path, sizeof(child->path), child_path);
            child->is_dir = is_dir;
            child->depth  = depth + 1;
        }

        node->children = (CMFileNode **)realloc(node->children,
                            (node->child_count + 1) * sizeof(CMFileNode *));
        node->children[node->child_count++] = child;
    }
    closedir(dir);

    if (node->child_count > 1) {
        qsort(node->children, node->child_count, sizeof(CMFileNode *), cmp_nodes);
    }
    return node;
}

static void flat_push(CMFileTree *ft, CMFileNode *n) {
    if (ft->count >= ft->cap) {
        size_t new_cap = ft->cap ? ft->cap * 2 : 64;
        ft->items = (CMFileNode **)realloc(ft->items, new_cap * sizeof(CMFileNode *));
        ft->cap   = new_cap;
    }
    ft->items[ft->count++] = n;
}

static void flatten_rec(CMFileTree *ft, CMFileNode *n, bool skip_self) {
    if (!n) return;
    if (!skip_self) flat_push(ft, n);
    if (n->is_dir && (skip_self || n->is_expanded)) {
        for (size_t i = 0; i < n->child_count; i++) {
            flatten_rec(ft, n->children[i], false);
        }
    }
}

void cm_ftree_init(CMFileTree *ft, const char *root_dir) {
    memset(ft, 0, sizeof(*ft));
    cm_abspath(root_dir ? root_dir : ".", ft->root_dir, sizeof(ft->root_dir));
    ft->show_hidden = false;
    cm_ftree_refresh(ft);
}

void cm_ftree_free(CMFileTree *ft) {
    if (!ft) return;
    node_free(ft->root);
    free(ft->items);
    memset(ft, 0, sizeof(*ft));
}

void cm_ftree_refresh(CMFileTree *ft) {
    if (!ft) return;
    CMFileNode *old = ft->root;
    const char *base = cm_path_basename(ft->root_dir);
    ft->root = scan_dir(ft->root_dir, base && *base ? base : ft->root_dir,
                        0, ft->show_hidden, old);
    node_free(old);
    cm_ftree_rebuild_flat(ft);
}

void cm_ftree_rebuild_flat(CMFileTree *ft) {
    ft->count = 0;
    if (ft->root) flatten_rec(ft, ft->root, false);
}

static CMFileNode *find_node_rec(CMFileNode *node, const char *path) {
    if (!node || !path) return NULL;
    if (strcmp(node->path, path) == 0) return node;
    for (size_t i = 0; i < node->child_count; i++) {
        CMFileNode *found = find_node_rec(node->children[i], path);
        if (found) return found;
    }
    return NULL;
}

static bool expand_to_rec(CMFileNode *node, const char *target_dir) {
    if (!node || !node->is_dir) return false;
    if (strcmp(node->path, target_dir) == 0) {
        node->is_expanded = true;
        return true;
    }
    for (size_t i = 0; i < node->child_count; i++) {
        if (node->children[i]->is_dir && expand_to_rec(node->children[i], target_dir)) {
            node->is_expanded = true;
            return true;
        }
    }
    return false;
}

void cm_ftree_toggle_expand(CMFileTree *ft, CMFileNode *node) {
    if (!ft || !node || !node->is_dir) return;
    node->is_expanded = !node->is_expanded;
    cm_ftree_rebuild_flat(ft);
}

void cm_ftree_set_expanded(CMFileTree *ft, const char *path, bool expanded) {
    if (!ft || !ft->root || !path) return;
    if (expanded) {
        if (expand_to_rec(ft->root, path)) {
            cm_ftree_rebuild_flat(ft);
        }
        return;
    }
    CMFileNode *node = find_node_rec(ft->root, path);
    if (!node || !node->is_dir || !node->is_expanded) return;
    node->is_expanded = false;
    cm_ftree_rebuild_flat(ft);
}

CMFileNode *cm_ftree_get(const CMFileTree *ft, size_t idx) {
    if (!ft || idx >= ft->count) return NULL;
    return ft->items[idx];
}

CMFileNode *cm_ftree_find_by_path(const CMFileTree *ft, const char *path) {
    if (!ft || !ft->root || !path) return NULL;
    return find_node_rec(ft->root, path);
}

const char *cm_ftree_target_dir(const CMFileTree *ft, size_t selected_idx) {
    CMFileNode *n = cm_ftree_get(ft, selected_idx);
    if (!n) return ft->root_dir;
    if (n->is_dir) return n->path;
    static char buf[CM_MAX_PATH];
    cm_path_dirname(buf, sizeof(buf), n->path);
    return buf;
}
