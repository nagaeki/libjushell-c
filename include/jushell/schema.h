#ifndef JUSHELL_SCHEMA_H
#define JUSHELL_SCHEMA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <jushell/result.h>

typedef enum jushell_node_kind {
    JUSHELL_NODE_OBJECT = 1,
    JUSHELL_NODE_MAP = 2,
    JUSHELL_NODE_LIST = 3,
    JUSHELL_NODE_LEAF = 4
} jushell_node_kind;

typedef enum jushell_leaf_type {
    JUSHELL_LEAF_STRING = 1,
    JUSHELL_LEAF_INT64 = 2,
    JUSHELL_LEAF_UINT64 = 3,
    JUSHELL_LEAF_DOUBLE = 4,
    JUSHELL_LEAF_BOOL = 5,
    JUSHELL_LEAF_ENUM = 6
} jushell_leaf_type;

typedef jushell_status (*jushell_node_validator_fn)(
    void *context,
    const jushell_path *path,
    const jushell_value *previous,
    const jushell_value *proposed,
    jushell_result *result);

typedef jushell_status (*jushell_map_key_validator_fn)(
    void *context,
    const char *key,
    size_t key_length,
    jushell_result *result);

typedef struct jushell_node_desc jushell_node_desc;

struct jushell_node_desc {
    uint32_t abi_version;
    size_t struct_size;
    const char *name;
    jushell_node_kind kind;
    bool required;
    const jushell_node_desc *children;
    size_t child_count;
    const jushell_node_desc *dynamic_child;
    const jushell_node_desc *list_item;
    const char *identity_leaf;
    jushell_leaf_type leaf_type;
    const char *const *enum_values;
    size_t enum_count;
    jushell_node_validator_fn validator;
    void *validator_context;
    jushell_map_key_validator_fn map_key_validator;
    void *map_key_validator_context;
};

JUSHELL_PUBLIC jushell_result *
jushell_schema_validate(const jushell_node_desc *schema);

#if defined(JUSHELL_SCHEMA_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#include <string.h>

static bool
jushell_schema_name_valid(const char *name)
{
    return name != NULL && name[0] != '\0' && strchr(name, '/') == NULL;
}

static bool
jushell_schema_leaf_type_valid(jushell_leaf_type leaf_type)
{
    return leaf_type >= JUSHELL_LEAF_STRING &&
           leaf_type <= JUSHELL_LEAF_ENUM;
}

static const jushell_node_desc *
jushell_schema_child_named(const jushell_node_desc *node, const char *name)
{
    for (size_t i = 0; i < node->child_count; ++i) {
        if (strcmp(node->children[i].name, name) == 0) {
            return &node->children[i];
        }
    }
    return NULL;
}

static bool
jushell_schema_enum_value_valid(const jushell_node_desc *node)
{
    if (node->enum_count == 0 || node->enum_values == NULL) {
        return false;
    }
    for (size_t i = 0; i < node->enum_count; ++i) {
        if (node->enum_values[i] == NULL ||
            node->enum_values[i][0] == '\0') {
            return false;
        }
        for (size_t j = i + 1; j < node->enum_count; ++j) {
            if (strcmp(node->enum_values[i], node->enum_values[j]) == 0) {
                return false;
            }
        }
    }
    return true;
}

typedef struct jushell_schema_validation_frame {
    const jushell_node_desc *node;
    const struct jushell_schema_validation_frame *parent;
} jushell_schema_validation_frame;

static bool
jushell_schema_validate_node(
    const jushell_node_desc *node,
    bool root,
    const jushell_schema_validation_frame *parent,
    const char **reason)
{
    const jushell_schema_validation_frame frame = {node, parent};
    if (node == NULL) {
        *reason = "schema node is null";
        return false;
    }
    for (const jushell_schema_validation_frame *ancestor = parent;
         ancestor != NULL;
         ancestor = ancestor->parent) {
        if (ancestor->node == node) {
            *reason = "schema node graph is cyclic";
            return false;
        }
    }
    if (node->abi_version != JUSHELL_ABI_VERSION) {
        *reason = "schema node ABI version is unsupported";
        return false;
    }
    if (node->struct_size < sizeof(jushell_node_desc)) {
        *reason = "schema node descriptor is too small";
        return false;
    }
    if (!jushell_schema_name_valid(node->name)) {
        *reason = "schema node name is invalid";
        return false;
    }
    if (root && node->kind != JUSHELL_NODE_OBJECT) {
        *reason = "schema root must be an object";
        return false;
    }

    switch (node->kind) {
    case JUSHELL_NODE_OBJECT:
        if (node->dynamic_child != NULL || node->list_item != NULL ||
            node->identity_leaf != NULL ||
            node->enum_values != NULL || node->enum_count != 0) {
            *reason = "object schema contains non-object fields";
            return false;
        }
        if ((node->child_count == 0) != (node->children == NULL)) {
            *reason = "object schema child fields are inconsistent";
            return false;
        }
        for (size_t i = 0; i < node->child_count; ++i) {
            if (!jushell_schema_validate_node(
                    &node->children[i], false, &frame, reason)) {
                return false;
            }
        }
        for (size_t i = 0; i < node->child_count; ++i) {
            for (size_t j = i + 1; j < node->child_count; ++j) {
                if (strcmp(node->children[i].name, node->children[j].name) ==
                    0) {
                    *reason = "object schema child names are not unique";
                    return false;
                }
            }
        }
        return true;

    case JUSHELL_NODE_MAP:
        if (node->dynamic_child == NULL || node->child_count != 0 ||
            node->children != NULL || node->list_item != NULL ||
            node->identity_leaf != NULL ||
            node->enum_values != NULL || node->enum_count != 0) {
            *reason = "map schema shape is invalid";
            return false;
        }
        return jushell_schema_validate_node(
            node->dynamic_child, false, &frame, reason);

    case JUSHELL_NODE_LIST: {
        const jushell_node_desc *identity;
        if (node->list_item == NULL || node->child_count != 0 ||
            node->children != NULL || node->dynamic_child != NULL ||
            node->identity_leaf == NULL ||
            node->identity_leaf[0] == '\0' ||
            node->enum_values != NULL || node->enum_count != 0) {
            *reason = "list schema shape is invalid";
            return false;
        }
        if (!jushell_schema_validate_node(
                node->list_item, false, &frame, reason)) {
            return false;
        }
        if (node->list_item->kind != JUSHELL_NODE_OBJECT) {
            *reason = "list item must be an object";
            return false;
        }
        identity = jushell_schema_child_named(
            node->list_item, node->identity_leaf);
        if (identity == NULL || identity->kind != JUSHELL_NODE_LEAF ||
            !identity->required ||
            (identity->leaf_type != JUSHELL_LEAF_STRING &&
             identity->leaf_type != JUSHELL_LEAF_ENUM)) {
            *reason = "list identity leaf is invalid";
            return false;
        }
        return true;
    }

    case JUSHELL_NODE_LEAF:
        if (node->child_count != 0 || node->children != NULL ||
            node->dynamic_child != NULL || node->list_item != NULL ||
            node->identity_leaf != NULL ||
            node->map_key_validator != NULL ||
            node->map_key_validator_context != NULL ||
            !jushell_schema_leaf_type_valid(node->leaf_type)) {
            *reason = "leaf schema shape is invalid";
            return false;
        }
        if (node->leaf_type == JUSHELL_LEAF_ENUM) {
            if (!jushell_schema_enum_value_valid(node)) {
                *reason = "enum schema values are invalid";
                return false;
            }
        } else if (node->enum_count != 0 || node->enum_values != NULL) {
            *reason = "non-enum leaf declares enum values";
            return false;
        }
        return true;

    default:
        *reason = "schema node kind is unsupported";
        return false;
    }
}

jushell_result *
jushell_schema_validate(const jushell_node_desc *schema)
{
    const char *reason = NULL;
    jushell_result *result;
    if (jushell_schema_validate_node(schema, true, NULL, &reason)) {
        return jushell_result_new(JUSHELL_STATUS_OK, "schema is valid");
    }
    result = jushell_result_new(JUSHELL_STATUS_INVALID_VALUE, reason);
    return result;
}
#endif

#endif
