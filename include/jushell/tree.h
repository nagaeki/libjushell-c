#ifndef JUSHELL_TREE_H
#define JUSHELL_TREE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <jushell/schema.h>

typedef struct jushell_tree jushell_tree;

JUSHELL_PUBLIC jushell_path *
jushell_path_create(const char *text, size_t length, jushell_result **result);

JUSHELL_PUBLIC jushell_path *
jushell_path_from_segments(
    const char *const *segments,
    size_t segment_count,
    jushell_result **result);

JUSHELL_PUBLIC const char *
jushell_path_text(const jushell_path *path);

JUSHELL_PUBLIC size_t
jushell_path_segment_count(const jushell_path *path);

JUSHELL_PUBLIC const char *
jushell_path_segment(const jushell_path *path, size_t index);

JUSHELL_PUBLIC void
jushell_path_destroy(jushell_path *path);

/*
 * Value constructors are fallible. The optional result out-parameter is set
 * to NULL on success or to a structured diagnostic on failure. Returned
 * values are owned by the caller.
 */
JUSHELL_PUBLIC jushell_value *
jushell_value_string(
    const char *value,
    size_t length,
    jushell_result **result);

JUSHELL_PUBLIC jushell_value *
jushell_value_int64(int64_t value, jushell_result **result);

JUSHELL_PUBLIC jushell_value *
jushell_value_uint64(uint64_t value, jushell_result **result);

JUSHELL_PUBLIC jushell_value *
jushell_value_double(double value, jushell_result **result);

JUSHELL_PUBLIC jushell_value *
jushell_value_bool(bool value, jushell_result **result);

JUSHELL_PUBLIC jushell_value *
jushell_value_enum(
    const char *value,
    size_t length,
    jushell_result **result);

JUSHELL_PUBLIC jushell_leaf_type
jushell_value_type(const jushell_value *value);

JUSHELL_PUBLIC const char *
jushell_value_as_string(const jushell_value *value, size_t *length);

JUSHELL_PUBLIC int64_t
jushell_value_as_int64(const jushell_value *value);

JUSHELL_PUBLIC uint64_t
jushell_value_as_uint64(const jushell_value *value);

JUSHELL_PUBLIC double
jushell_value_as_double(const jushell_value *value);

JUSHELL_PUBLIC bool
jushell_value_as_bool(const jushell_value *value);

JUSHELL_PUBLIC void
jushell_value_destroy(jushell_value *value);

JUSHELL_PUBLIC jushell_tree *
jushell_tree_create(const jushell_node_desc *schema, jushell_result **result);

JUSHELL_PUBLIC jushell_tree *
jushell_tree_copy(const jushell_tree *tree, jushell_result **result);

JUSHELL_PUBLIC jushell_result *
jushell_tree_set(
    jushell_tree *tree,
    const jushell_path *path,
    const jushell_value *value);

JUSHELL_PUBLIC jushell_result *
jushell_tree_edit(jushell_tree *tree, const jushell_path *path);

JUSHELL_PUBLIC jushell_result *
jushell_tree_delete(jushell_tree *tree, const jushell_path *path);

JUSHELL_PUBLIC const jushell_value *
jushell_tree_get(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result);

JUSHELL_PUBLIC bool
jushell_tree_contains(const jushell_tree *tree, const jushell_path *path);

JUSHELL_PUBLIC jushell_node_kind
jushell_tree_kind_at(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result);

JUSHELL_PUBLIC jushell_leaf_type
jushell_tree_leaf_type_at(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result);

/*
 * Child names are returned in stored order: schema order for objects,
 * bytewise order for maps, and insertion order for named-list items.
 */
JUSHELL_PUBLIC const char *
jushell_tree_child_name_at(
    const jushell_tree *tree,
    const jushell_path *path,
    size_t index);

/*
 * Returns the schema-owned identity leaf name for a named list. The pointer
 * remains valid for the lifetime of the static Configuration Schema.
 */
JUSHELL_PUBLIC const char *
jushell_tree_identity_leaf_at(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result);

/*
 * Canonical JSON uses schema order for objects, bytewise-sorted map keys, and
 * stored list order. The returned JSON is NUL-terminated; length excludes the
 * terminator. Deserialization rejects documents that do not conform to schema.
 */
JUSHELL_PUBLIC char *
jushell_tree_to_json(
    const jushell_tree *tree,
    size_t *length,
    jushell_result **result);

JUSHELL_PUBLIC jushell_tree *
jushell_tree_from_json(
    const jushell_node_desc *schema,
    const char *bytes,
    size_t length,
    jushell_result **result);

JUSHELL_PUBLIC void
jushell_tree_destroy(jushell_tree *tree);

#if defined(JUSHELL_TREE_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#include <errno.h>
#include <json-c/json.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct jushell_path {
    char *text;
    char **segments;
    size_t segment_count;
};

struct jushell_value {
    jushell_leaf_type type;
    char *text;
    size_t length;
    union {
        int64_t int64_value;
        uint64_t uint64_value;
        double double_value;
        bool bool_value;
    } data;
};

typedef struct jushell_tree_node {
    const jushell_node_desc *schema;
    char *name;
    jushell_value *value;
    struct jushell_tree_node *children;
    struct jushell_tree_node *next;
    bool list_item;
    bool identity_leaf;
} jushell_tree_node;

struct jushell_tree {
    const jushell_node_desc *schema;
    jushell_tree_node *root;
};

static char *
jushell_string_copy(const char *text, size_t length)
{
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        return NULL;
    }
    if (length != 0) {
        memcpy(copy, text, length);
    }
    copy[length] = '\0';
    return copy;
}

static void
jushell_free_segments(char **segments, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        free(segments[i]);
    }
    free(segments);
}

static jushell_path *
jushell_path_build(
    const char *const *segments,
    size_t segment_count,
    jushell_result **result_out)
{
    jushell_path *path;
    size_t text_length = 2;
    if (result_out != NULL) {
        *result_out = NULL;
    }
    path = calloc(1, sizeof(*path));
    if (path == NULL) {
        goto internal_error;
    }
    path->segments = calloc(segment_count == 0 ? 1 : segment_count,
                            sizeof(*path->segments));
    if (path->segments == NULL) {
        goto internal_error;
    }
    path->segment_count = segment_count;
    for (size_t i = 0; i < segment_count; ++i) {
        size_t length;
        if (segments[i] == NULL || segments[i][0] == '\0') {
            if (result_out != NULL) {
                *result_out =
                    jushell_result_new(
                        JUSHELL_STATUS_INVALID_PATH,
                        "path contains an empty segment");
            }
            jushell_path_destroy(path);
            return NULL;
        }
        length = strlen(segments[i]);
        path->segments[i] = jushell_string_copy(segments[i], length);
        if (path->segments[i] == NULL) {
            goto internal_error;
        }
        text_length += length + 1;
    }
    path->text = malloc(text_length);
    if (path->text == NULL) {
        goto internal_error;
    }
    path->text[0] = '\0';
    if (segment_count == 0) {
        strcpy(path->text, "/");
    } else {
        strcat(path->text, "/");
        for (size_t i = 0; i < segment_count; ++i) {
            if (i != 0) {
                strcat(path->text, "/");
            }
            strcat(path->text, path->segments[i]);
        }
    }
    return path;

internal_error:
    if (result_out != NULL) {
        *result_out =
            jushell_result_new(JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    jushell_path_destroy(path);
    return NULL;
}

jushell_path *
jushell_path_create(const char *text, size_t length, jushell_result **result)
{
    char **segments = NULL;
    size_t segment_count = 0;
    size_t start;
    jushell_path *path;
    if (result != NULL) {
        *result = NULL;
    }
    if (text == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH, "path is null");
        }
        return NULL;
    }
    if (length == 0 || (length == 1 && text[0] == '/')) {
        return jushell_path_build(NULL, 0, result);
    }
    if (text[0] != '/' || text[length - 1] == '/' ||
        memchr(text, '\0', length) != NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH,
                "path must be a non-empty absolute segment sequence");
        }
        return NULL;
    }
    for (size_t i = 1; i < length; ++i) {
        if (text[i] == '/') {
            ++segment_count;
        }
    }
    ++segment_count;
    segments = calloc(segment_count, sizeof(*segments));
    if (segments == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    start = 1;
    for (size_t i = 1, index = 0; i <= length; ++i) {
        if (i == length || text[i] == '/') {
            size_t segment_length = i - start;
            if (segment_length == 0) {
                jushell_free_segments(segments, index);
                if (result != NULL) {
                    *result = jushell_result_new(
                        JUSHELL_STATUS_INVALID_PATH,
                        "path contains an empty segment");
                }
                return NULL;
            }
            segments[index] = jushell_string_copy(text + start, segment_length);
            if (segments[index] == NULL) {
                jushell_free_segments(segments, index);
                if (result != NULL) {
                    *result = jushell_result_new(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                return NULL;
            }
            ++index;
            start = i + 1;
        }
    }
    path = jushell_path_build(
        (const char *const *)segments, segment_count, result);
    jushell_free_segments(segments, segment_count);
    return path;
}

jushell_path *
jushell_path_from_segments(
    const char *const *segments,
    size_t segment_count,
    jushell_result **result)
{
    if (segment_count != 0 && segments == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH, "path segments are null");
        }
        return NULL;
    }
    return jushell_path_build(segments, segment_count, result);
}

const char *
jushell_path_text(const jushell_path *path)
{
    return path == NULL ? NULL : path->text;
}

size_t
jushell_path_segment_count(const jushell_path *path)
{
    return path == NULL ? 0 : path->segment_count;
}

const char *
jushell_path_segment(const jushell_path *path, size_t index)
{
    if (path == NULL || index >= path->segment_count) {
        return NULL;
    }
    return path->segments[index];
}

void
jushell_path_destroy(jushell_path *path)
{
    if (path == NULL) {
        return;
    }
    jushell_free_segments(path->segments, path->segment_count);
    free(path->text);
    free(path);
}

static jushell_value *
jushell_value_new(jushell_leaf_type type)
{
    jushell_value *value = calloc(1, sizeof(*value));
    if (value != NULL) {
        value->type = type;
    }
    return value;
}

static jushell_value *
jushell_value_error(
    jushell_result **result,
    jushell_status status,
    const char *message)
{
    if (result != NULL) {
        *result = jushell_result_new(status, message);
    }
    return NULL;
}

jushell_value *
jushell_value_string(
    const char *value,
    size_t length,
    jushell_result **result)
{
    jushell_value *constructed;
    if (result != NULL) {
        *result = NULL;
    }
    if (value == NULL && length != 0) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INVALID_VALUE, "string value is null");
    }
    constructed = jushell_value_new(JUSHELL_LEAF_STRING);
    if (constructed == NULL) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->text =
        jushell_string_copy(value == NULL ? "" : value, length);
    if (constructed->text == NULL) {
        free(constructed);
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->length = length;
    return constructed;
}

jushell_value *
jushell_value_int64(int64_t value, jushell_result **result)
{
    jushell_value *constructed;
    if (result != NULL) {
        *result = NULL;
    }
    constructed = jushell_value_new(JUSHELL_LEAF_INT64);
    if (constructed == NULL) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->data.int64_value = value;
    return constructed;
}

jushell_value *
jushell_value_uint64(uint64_t value, jushell_result **result)
{
    jushell_value *constructed;
    if (result != NULL) {
        *result = NULL;
    }
    constructed = jushell_value_new(JUSHELL_LEAF_UINT64);
    if (constructed == NULL) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->data.uint64_value = value;
    return constructed;
}

jushell_value *
jushell_value_double(double value, jushell_result **result)
{
    jushell_value *constructed;
    if (result != NULL) {
        *result = NULL;
    }
    if (!isfinite(value)) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INVALID_VALUE, "double value is not finite");
    }
    constructed = jushell_value_new(JUSHELL_LEAF_DOUBLE);
    if (constructed == NULL) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->data.double_value = value;
    return constructed;
}

jushell_value *
jushell_value_bool(bool value, jushell_result **result)
{
    jushell_value *constructed;
    if (result != NULL) {
        *result = NULL;
    }
    constructed = jushell_value_new(JUSHELL_LEAF_BOOL);
    if (constructed == NULL) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->data.bool_value = value;
    return constructed;
}

jushell_value *
jushell_value_enum(
    const char *value,
    size_t length,
    jushell_result **result)
{
    jushell_value *constructed;
    if (result != NULL) {
        *result = NULL;
    }
    if (value == NULL || length == 0) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INVALID_VALUE, "enum value is empty");
    }
    constructed = jushell_value_new(JUSHELL_LEAF_ENUM);
    if (constructed == NULL) {
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->text = jushell_string_copy(value, length);
    if (constructed->text == NULL) {
        free(constructed);
        return jushell_value_error(
            result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    constructed->length = length;
    return constructed;
}

jushell_leaf_type
jushell_value_type(const jushell_value *value)
{
    return value == NULL ? 0 : value->type;
}

const char *
jushell_value_as_string(const jushell_value *value, size_t *length)
{
    if (value == NULL ||
        (value->type != JUSHELL_LEAF_STRING &&
         value->type != JUSHELL_LEAF_ENUM)) {
        if (length != NULL) {
            *length = 0;
        }
        return NULL;
    }
    if (length != NULL) {
        *length = value->length;
    }
    return value->text;
}

int64_t
jushell_value_as_int64(const jushell_value *value)
{
    return value != NULL && value->type == JUSHELL_LEAF_INT64
               ? value->data.int64_value
               : 0;
}

uint64_t
jushell_value_as_uint64(const jushell_value *value)
{
    return value != NULL && value->type == JUSHELL_LEAF_UINT64
               ? value->data.uint64_value
               : 0;
}

double
jushell_value_as_double(const jushell_value *value)
{
    return value != NULL && value->type == JUSHELL_LEAF_DOUBLE
               ? value->data.double_value
               : 0.0;
}

bool
jushell_value_as_bool(const jushell_value *value)
{
    return value != NULL && value->type == JUSHELL_LEAF_BOOL
               ? value->data.bool_value
               : false;
}

void
jushell_value_destroy(jushell_value *value)
{
    if (value != NULL) {
        free(value->text);
        free(value);
    }
}

static jushell_value *
jushell_value_copy(const jushell_value *value)
{
    if (value == NULL) {
        return NULL;
    }
    switch (value->type) {
    case JUSHELL_LEAF_STRING:
        return jushell_value_string(value->text, value->length, NULL);
    case JUSHELL_LEAF_ENUM:
        return jushell_value_enum(value->text, value->length, NULL);
    case JUSHELL_LEAF_INT64:
        return jushell_value_int64(value->data.int64_value, NULL);
    case JUSHELL_LEAF_UINT64:
        return jushell_value_uint64(value->data.uint64_value, NULL);
    case JUSHELL_LEAF_DOUBLE:
        return jushell_value_double(value->data.double_value, NULL);
    case JUSHELL_LEAF_BOOL:
        return jushell_value_bool(value->data.bool_value, NULL);
    default:
        return NULL;
    }
}

static jushell_tree_node *
jushell_tree_node_new(
    const jushell_node_desc *schema,
    const char *name,
    bool list_item)
{
    jushell_tree_node *node = calloc(1, sizeof(*node));
    if (node == NULL) {
        return NULL;
    }
    node->schema = schema;
    node->list_item = list_item;
    if (name != NULL) {
        node->name = jushell_string_copy(name, strlen(name));
        if (node->name == NULL) {
            free(node);
            return NULL;
        }
    }
    return node;
}

static void
jushell_tree_node_destroy(jushell_tree_node *node)
{
    while (node != NULL) {
        jushell_tree_node *next = node->next;
        jushell_tree_node_destroy(node->children);
        jushell_value_destroy(node->value);
        free(node->name);
        free(node);
        node = next;
    }
}

static jushell_tree_node *
jushell_tree_node_copy(const jushell_tree_node *source)
{
    jushell_tree_node *first = NULL;
    jushell_tree_node **tail = &first;
    for (; source != NULL; source = source->next) {
        jushell_tree_node *copy =
            jushell_tree_node_new(source->schema, source->name, source->list_item);
        if (copy == NULL) {
            jushell_tree_node_destroy(first);
            return NULL;
        }
        copy->identity_leaf = source->identity_leaf;
        copy->value = jushell_value_copy(source->value);
        if (source->value != NULL && copy->value == NULL) {
            jushell_tree_node_destroy(copy);
            jushell_tree_node_destroy(first);
            return NULL;
        }
        copy->children = jushell_tree_node_copy(source->children);
        if (source->children != NULL && copy->children == NULL) {
            jushell_tree_node_destroy(copy);
            jushell_tree_node_destroy(first);
            return NULL;
        }
        *tail = copy;
        tail = &copy->next;
    }
    return first;
}

static jushell_tree_node *
jushell_tree_find_child(jushell_tree_node *parent, const char *name)
{
    for (jushell_tree_node *child = parent->children;
         child != NULL;
         child = child->next) {
        if (child->name != NULL && strcmp(child->name, name) == 0) {
            return child;
        }
    }
    return NULL;
}

static void
jushell_tree_attach_child(
    jushell_tree_node *parent,
    jushell_tree_node *child)
{
    jushell_tree_node **position = &parent->children;
    if (parent->schema->kind == JUSHELL_NODE_OBJECT) {
        size_t child_index = parent->schema->child_count;
        for (size_t i = 0; i < parent->schema->child_count; ++i) {
            if (&parent->schema->children[i] == child->schema) {
                child_index = i;
                break;
            }
        }
        while (*position != NULL) {
            size_t position_index = parent->schema->child_count;
            for (size_t i = 0; i < parent->schema->child_count; ++i) {
                if (&parent->schema->children[i] == (*position)->schema) {
                    position_index = i;
                    break;
                }
            }
            if (position_index > child_index) {
                break;
            }
            position = &(*position)->next;
        }
    } else if (parent->schema->kind == JUSHELL_NODE_MAP) {
        while (*position != NULL &&
               strcmp((*position)->name, child->name) < 0) {
            position = &(*position)->next;
        }
    } else {
        while (*position != NULL) {
            position = &(*position)->next;
        }
    }
    child->next = *position;
    *position = child;
}

static jushell_tree_node *
jushell_tree_find_list_item(
    jushell_tree_node *list,
    const char *identity)
{
    if (list->schema->identity_leaf == NULL) {
        return NULL;
    }
    for (jushell_tree_node *item = list->children;
         item != NULL;
         item = item->next) {
        jushell_tree_node *identity_node =
            jushell_tree_find_child(item, list->schema->identity_leaf);
        size_t length = 0;
        const char *text;
        if (identity_node == NULL || identity_node->value == NULL) {
            continue;
        }
        text = jushell_value_as_string(identity_node->value, &length);
        if (text != NULL && strlen(identity) == length &&
            memcmp(text, identity, length) == 0) {
            return item;
        }
    }
    return NULL;
}

static bool
jushell_tree_result_append_warnings(
    jushell_result *destination,
    const jushell_result *source)
{
    for (size_t i = 0; i < jushell_result_warning_count(source); ++i) {
        if (!jushell_result_add_warning(
                destination, jushell_result_warning(source, i))) {
            return false;
        }
    }
    return true;
}

static bool
jushell_tree_result_accumulate(
    jushell_result **warnings,
    jushell_result *candidate)
{
    if (candidate == NULL || jushell_result_warning_count(candidate) == 0) {
        jushell_result_destroy(candidate);
        return true;
    }
    if (*warnings == NULL) {
        *warnings = candidate;
        return true;
    }
    if (!jushell_tree_result_append_warnings(*warnings, candidate)) {
        jushell_result_destroy(candidate);
        jushell_result_destroy(*warnings);
        *warnings = NULL;
        return false;
    }
    jushell_result_destroy(candidate);
    return true;
}

static jushell_result *
jushell_tree_result_with_warnings(
    jushell_result *result,
    jushell_result *warnings)
{
    if (result == NULL) {
        jushell_result_destroy(warnings);
        return jushell_result_new(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    if (warnings == NULL) {
        return result;
    }
    if (!jushell_tree_result_append_warnings(result, warnings)) {
        jushell_result_destroy(result);
        jushell_result_destroy(warnings);
        return jushell_result_new(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    jushell_result_destroy(warnings);
    return result;
}

static jushell_result *
jushell_tree_walk(
    jushell_tree_node **current,
    const jushell_path *path,
    bool create,
    const char **error)
{
    jushell_result *warnings = NULL;
    for (size_t i = 0; i < path->segment_count; ++i) {
        const char *segment = path->segments[i];
        jushell_node_kind kind;
        if (*current == NULL) {
            *error = "tree node is missing";
            return jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH, *error);
        }
        kind = (*current)->schema->kind;
        if (kind == JUSHELL_NODE_OBJECT) {
            const jushell_node_desc *child_schema =
                jushell_schema_child_named((*current)->schema, segment);
            jushell_tree_node *child;
            if (child_schema == NULL) {
                *error = "path does not match an object child";
                return jushell_tree_result_with_warnings(
                    jushell_result_new(
                        JUSHELL_STATUS_INVALID_PATH, *error),
                    warnings);
            }
            child = jushell_tree_find_child(*current, segment);
            if (child == NULL) {
                if (!create) {
                    *error = "object child does not exist";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INVALID_PATH, *error),
                        warnings);
                }
                child = jushell_tree_node_new(child_schema, segment, false);
                if (child == NULL) {
                    *error = "out of memory";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INTERNAL_ERROR, *error),
                        warnings);
                }
                jushell_tree_attach_child(*current, child);
            }
            *current = child;
        } else if (kind == JUSHELL_NODE_MAP) {
            jushell_tree_node *child = jushell_tree_find_child(*current, segment);
            if (child == NULL) {
                jushell_result *callback_result;
                jushell_status callback_status;
                if (!create) {
                    *error = "map key does not exist";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INVALID_PATH, *error),
                        warnings);
                }
                callback_result =
                    jushell_result_new(JUSHELL_STATUS_OK, NULL);
                if (callback_result == NULL) {
                    *error = "out of memory";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INTERNAL_ERROR, *error),
                        warnings);
                }
                callback_status = JUSHELL_STATUS_OK;
                if ((*current)->schema->map_key_validator != NULL) {
                    callback_status =
                        (*current)->schema->map_key_validator(
                            (*current)->schema->map_key_validator_context,
                            segment,
                            strlen(segment),
                            callback_result);
                }
                if (callback_status != JUSHELL_STATUS_OK) {
                    if (jushell_result_status(callback_result) ==
                        JUSHELL_STATUS_OK) {
                        jushell_result_fail(
                            callback_result,
                            callback_status,
                            "map key was rejected");
                    }
                    return jushell_tree_result_with_warnings(
                        callback_result, warnings);
                }
                if (!jushell_tree_result_accumulate(
                        &warnings, callback_result)) {
                    return jushell_result_new(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                child = jushell_tree_node_new(
                    (*current)->schema->dynamic_child, segment, false);
                if (child == NULL) {
                    *error = "out of memory";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INTERNAL_ERROR, *error),
                        warnings);
                }
                jushell_tree_attach_child(*current, child);
            }
            *current = child;
        } else if (kind == JUSHELL_NODE_LIST) {
            jushell_tree_node *child =
                jushell_tree_find_list_item(*current, segment);
            if (child == NULL) {
                jushell_tree_node *identity_node;
                const jushell_node_desc *identity_schema =
                    jushell_schema_child_named(
                        (*current)->schema->list_item,
                        (*current)->schema->identity_leaf);
                if (!create) {
                    *error = "named-list identity does not exist";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INVALID_PATH, *error),
                        warnings);
                }
                child = jushell_tree_node_new(
                    (*current)->schema->list_item,
                    segment,
                    true);
                if (child == NULL) {
                    *error = "out of memory";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INTERNAL_ERROR, *error),
                        warnings);
                }
                identity_node = jushell_tree_node_new(
                    identity_schema,
                    identity_schema->name,
                    false);
                if (identity_node == NULL) {
                    jushell_tree_node_destroy(child);
                    *error = "out of memory";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INTERNAL_ERROR, *error),
                        warnings);
                }
                identity_node->identity_leaf = true;
                if (identity_schema->leaf_type == JUSHELL_LEAF_ENUM) {
                    bool enum_match = false;
                    for (size_t i = 0; i < identity_schema->enum_count; ++i) {
                        if (strcmp(identity_schema->enum_values[i], segment) ==
                            0) {
                            enum_match = true;
                            break;
                        }
                    }
                    if (!enum_match) {
                        jushell_tree_node_destroy(identity_node);
                        jushell_tree_node_destroy(child);
                        *error = "named-list identity is not a valid enum";
                        return jushell_tree_result_with_warnings(
                            jushell_result_new(
                                JUSHELL_STATUS_INVALID_VALUE, *error),
                            warnings);
                    }
                    identity_node->value =
                        jushell_value_enum(segment, strlen(segment), NULL);
                } else {
                    identity_node->value =
                        jushell_value_string(segment, strlen(segment), NULL);
                }
                if (identity_node->value == NULL) {
                    jushell_tree_node_destroy(identity_node);
                    jushell_tree_node_destroy(child);
                    *error = "out of memory";
                    return jushell_tree_result_with_warnings(
                        jushell_result_new(
                            JUSHELL_STATUS_INTERNAL_ERROR, *error),
                        warnings);
                }
                if (identity_schema->validator != NULL) {
                    const char **identity_segments;
                    jushell_path *identity_path;
                    jushell_result *path_result = NULL;
                    jushell_result *validation;
                    jushell_status validation_status;

                    identity_segments = malloc(
                        (i + 2) * sizeof(*identity_segments));
                    if (identity_segments == NULL) {
                        jushell_tree_node_destroy(identity_node);
                        jushell_tree_node_destroy(child);
                        return jushell_tree_result_with_warnings(
                            jushell_result_new(
                                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory"),
                            warnings);
                    }
                    for (size_t j = 0; j <= i; ++j) {
                        identity_segments[j] = path->segments[j];
                    }
                    identity_segments[i + 1] = identity_schema->name;
                    identity_path = jushell_path_from_segments(
                        identity_segments, i + 2, &path_result);
                    free(identity_segments);
                    if (identity_path == NULL) {
                        jushell_tree_node_destroy(identity_node);
                        jushell_tree_node_destroy(child);
                        return jushell_tree_result_with_warnings(
                            path_result, warnings);
                    }
                    validation =
                        jushell_result_new(JUSHELL_STATUS_OK, NULL);
                    if (validation == NULL) {
                        jushell_path_destroy(identity_path);
                        jushell_tree_node_destroy(identity_node);
                        jushell_tree_node_destroy(child);
                        return jushell_tree_result_with_warnings(
                            jushell_result_new(
                                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory"),
                            warnings);
                    }
                    validation_status = identity_schema->validator(
                        identity_schema->validator_context,
                        identity_path,
                        NULL,
                        identity_node->value,
                        validation);
                    if (validation_status != JUSHELL_STATUS_OK) {
                        if (jushell_result_status(validation) ==
                            JUSHELL_STATUS_OK) {
                            jushell_result_fail(
                                validation,
                                validation_status,
                                "node validation failed");
                        }
                        jushell_path_destroy(identity_path);
                        jushell_tree_node_destroy(identity_node);
                        jushell_tree_node_destroy(child);
                        return jushell_tree_result_with_warnings(
                            validation, warnings);
                    }
                    jushell_path_destroy(identity_path);
                    if (!jushell_tree_result_accumulate(
                            &warnings, validation)) {
                        jushell_tree_node_destroy(identity_node);
                        jushell_tree_node_destroy(child);
                        return jushell_result_new(
                            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                    }
                }
                jushell_tree_attach_child(child, identity_node);
                jushell_tree_attach_child(*current, child);
            }
            *current = child;
        } else {
            *error = "path traverses through a leaf";
            return jushell_tree_result_with_warnings(
                jushell_result_new(JUSHELL_STATUS_INVALID_PATH, *error),
                warnings);
        }
    }
    return jushell_tree_result_with_warnings(
        jushell_result_new(JUSHELL_STATUS_OK, "path resolved"),
        warnings);
}

jushell_tree *
jushell_tree_create(const jushell_node_desc *schema, jushell_result **result)
{
    jushell_result *validation;
    jushell_tree *tree;
    jushell_tree_node *root;
    if (result != NULL) {
        *result = NULL;
    }
    validation = jushell_schema_validate(schema);
    if (validation == NULL ||
        jushell_result_status(validation) != JUSHELL_STATUS_OK) {
        if (result != NULL) {
            *result = validation;
        } else {
            jushell_result_destroy(validation);
        }
        return NULL;
    }
    jushell_result_destroy(validation);
    tree = calloc(1, sizeof(*tree));
    root = jushell_tree_node_new(schema, schema->name, false);
    if (tree == NULL || root == NULL) {
        free(tree);
        jushell_tree_node_destroy(root);
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    tree->schema = schema;
    tree->root = root;
    if (result != NULL) {
        *result = jushell_result_new(JUSHELL_STATUS_OK, "tree created");
    }
    return tree;
}

jushell_tree *
jushell_tree_copy(const jushell_tree *tree, jushell_result **result)
{
    jushell_tree *copy;
    if (result != NULL) {
        *result = NULL;
    }
    if (tree == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_VALUE, "tree is null");
        }
        return NULL;
    }
    copy = calloc(1, sizeof(*copy));
    if (copy == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    copy->schema = tree->schema;
    copy->root = jushell_tree_node_copy(tree->root);
    if (copy->root == NULL) {
        free(copy);
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    if (result != NULL) {
        *result = jushell_result_new(JUSHELL_STATUS_OK, "tree copied");
    }
    return copy;
}

static jushell_result *
jushell_tree_mutation_error(
    const jushell_path *path,
    const jushell_result *source)
{
    jushell_result *result =
        jushell_result_new(jushell_result_status(source),
                           jushell_result_message(source));
    if (result != NULL) {
        (void)jushell_result_set_path(result, jushell_path_text(path));
        if (!jushell_tree_result_append_warnings(result, source)) {
            jushell_result_destroy(result);
            return jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
    }
    return result;
}

static bool
jushell_tree_value_matches_schema(
    const jushell_node_desc *schema,
    const jushell_value *value)
{
    if (schema == NULL || value == NULL ||
        value->type != schema->leaf_type) {
        return false;
    }
    if (schema->leaf_type == JUSHELL_LEAF_ENUM) {
        for (size_t i = 0; i < schema->enum_count; ++i) {
            if (strlen(schema->enum_values[i]) == value->length &&
                memcmp(schema->enum_values[i], value->text, value->length) ==
                    0) {
                return true;
            }
        }
        return false;
    }
    return true;
}

jushell_result *
jushell_tree_set(
    jushell_tree *tree,
    const jushell_path *path,
    const jushell_value *value)
{
    jushell_tree *working;
    jushell_tree_node *node = NULL;
    jushell_value *previous;
    jushell_value *replacement;
    jushell_result *validation = NULL;
    const char *error = NULL;
    jushell_result *walk_result;
    jushell_result *walk_warnings = NULL;
    jushell_result *result;
    if (tree == NULL || path == NULL || value == NULL) {
        return jushell_result_new(
            JUSHELL_STATUS_INVALID_VALUE,
            "tree, path, and value are required");
    }
    working = jushell_tree_copy(tree, NULL);
    if (working == NULL) {
        return jushell_result_new(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    node = working->root;
    walk_result = jushell_tree_walk(&node, path, true, &error);
    if (jushell_result_status(walk_result) != JUSHELL_STATUS_OK) {
        result = jushell_tree_mutation_error(path, walk_result);
        jushell_result_destroy(walk_result);
        jushell_tree_destroy(working);
        return result;
    }
    if (jushell_result_warning_count(walk_result) != 0) {
        walk_warnings = walk_result;
        walk_result = NULL;
    }
    jushell_result_destroy(walk_result);
    if (node->schema->kind != JUSHELL_NODE_LEAF) {
        jushell_tree_destroy(working);
        result = jushell_result_new(
            JUSHELL_STATUS_INVALID_PATH, "set path does not name a leaf");
        result = jushell_tree_result_with_warnings(result, walk_warnings);
        (void)jushell_result_set_path(result, jushell_path_text(path));
        return result;
    }
    if (!jushell_tree_value_matches_schema(node->schema, value)) {
        jushell_tree_destroy(working);
        result = jushell_result_new(
            JUSHELL_STATUS_INVALID_VALUE,
            "value does not match the leaf type");
        result = jushell_tree_result_with_warnings(result, walk_warnings);
        (void)jushell_result_set_path(result, jushell_path_text(path));
        return result;
    }
    if (node->identity_leaf && node->value != NULL) {
        size_t previous_length = 0;
        size_t proposed_length = 0;
        const char *previous_text =
            jushell_value_as_string(node->value, &previous_length);
        const char *proposed_text =
            jushell_value_as_string(value, &proposed_length);
        if (previous_text == NULL || proposed_text == NULL ||
            previous_length != proposed_length ||
            memcmp(previous_text, proposed_text, previous_length) != 0) {
            jushell_tree_destroy(working);
            result = jushell_result_new(
                JUSHELL_STATUS_INVALID_VALUE,
                "named-list identity cannot be changed");
            result =
                jushell_tree_result_with_warnings(result, walk_warnings);
            (void)jushell_result_set_path(
                result, jushell_path_text(path));
            return result;
        }
    }
    previous = node->value;
    if (node->schema->validator != NULL) {
        jushell_status validation_status;
        validation = jushell_result_new(JUSHELL_STATUS_OK, NULL);
        if (validation == NULL) {
            result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            result =
                jushell_tree_result_with_warnings(result, walk_warnings);
            jushell_tree_destroy(working);
            return result;
        }
        validation_status = node->schema->validator(
            node->schema->validator_context,
            path,
            previous,
            value,
            validation);
        if (validation_status != JUSHELL_STATUS_OK) {
            if (jushell_result_status(validation) == JUSHELL_STATUS_OK) {
                jushell_result_fail(
                    validation,
                    validation_status,
                    "node validation failed");
            }
            validation =
                jushell_tree_result_with_warnings(validation, walk_warnings);
            (void)jushell_result_set_path(
                validation, jushell_path_text(path));
            jushell_tree_destroy(working);
            return validation;
        }
    }
    replacement = jushell_value_copy(value);
    if (replacement == NULL) {
        result = validation != NULL
                     ? validation
                     : jushell_result_new(
                           JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        if (validation != NULL) {
            jushell_result_fail(
                result, JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        result =
            jushell_tree_result_with_warnings(result, walk_warnings);
        jushell_tree_destroy(working);
        return result;
    }
    node->value = replacement;
    jushell_value_destroy(previous);
    jushell_tree_node_destroy(tree->root);
    tree->root = working->root;
    working->root = NULL;
    jushell_tree_destroy(working);
    if (validation != NULL) {
        result =
            jushell_tree_result_with_warnings(validation, walk_warnings);
    } else if (walk_warnings != NULL) {
        result = walk_warnings;
    } else {
        result = jushell_result_new(JUSHELL_STATUS_OK, "value set");
    }
    if (result == NULL) {
        return jushell_result_new(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    jushell_result_fail(result, JUSHELL_STATUS_OK, "value set");
    (void)jushell_result_set_path(result, jushell_path_text(path));
    return result;
}

jushell_result *
jushell_tree_edit(jushell_tree *tree, const jushell_path *path)
{
    jushell_tree *working;
    jushell_tree_node *node = NULL;
    const char *error = NULL;
    jushell_result *walk_result;
    jushell_result *result;
    if (tree == NULL || path == NULL) {
        return jushell_result_new(
            JUSHELL_STATUS_INVALID_VALUE, "tree and path are required");
    }
    working = jushell_tree_copy(tree, NULL);
    if (working == NULL) {
        return jushell_result_new(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    node = working->root;
    walk_result = jushell_tree_walk(&node, path, true, &error);
    if (jushell_result_status(walk_result) != JUSHELL_STATUS_OK) {
        result = jushell_tree_mutation_error(path, walk_result);
        jushell_result_destroy(walk_result);
        jushell_tree_destroy(working);
        return result;
    }
    jushell_result_destroy(walk_result);
    jushell_tree_node_destroy(tree->root);
    tree->root = working->root;
    working->root = NULL;
    jushell_tree_destroy(working);
    result = jushell_result_new(JUSHELL_STATUS_OK, "path edited");
    (void)jushell_result_set_path(result, jushell_path_text(path));
    return result;
}

jushell_result *
jushell_tree_delete(jushell_tree *tree, const jushell_path *path)
{
    jushell_tree_node *parent = NULL;
    jushell_tree_node *node;
    jushell_result *result;
    jushell_tree *working;
    if (tree == NULL || path == NULL || path->segment_count == 0) {
        return jushell_result_new(
            JUSHELL_STATUS_INVALID_PATH, "cannot delete the tree root");
    }
    working = jushell_tree_copy(tree, NULL);
    if (working == NULL) {
        return jushell_result_new(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    node = working->root;
    for (size_t i = 0; i < path->segment_count; ++i) {
        parent = node;
        if (parent->schema->kind == JUSHELL_NODE_OBJECT) {
            node = jushell_tree_find_child(parent, path->segments[i]);
        } else if (parent->schema->kind == JUSHELL_NODE_MAP) {
            node = jushell_tree_find_child(parent, path->segments[i]);
        } else if (parent->schema->kind == JUSHELL_NODE_LIST) {
            node = jushell_tree_find_list_item(
                parent, path->segments[i]);
        } else {
            node = NULL;
        }
        if (node == NULL) {
            jushell_tree_destroy(working);
            result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH, "delete path does not exist");
            (void)jushell_result_set_path(result, jushell_path_text(path));
            return result;
        }
    }
    if (node->identity_leaf) {
        jushell_tree_destroy(working);
        result = jushell_result_new(
            JUSHELL_STATUS_INVALID_PATH,
            "delete the named-list item instead of its identity leaf");
        (void)jushell_result_set_path(result, jushell_path_text(path));
        return result;
    }
    if (node->schema->validator != NULL) {
        jushell_result *validation =
            jushell_result_new(JUSHELL_STATUS_OK, NULL);
        jushell_status validation_status;
        if (validation == NULL) {
            jushell_tree_destroy(working);
            return jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        validation_status = node->schema->validator(
            node->schema->validator_context,
            path,
            node->value,
            NULL,
            validation);
        if (validation_status != JUSHELL_STATUS_OK) {
            if (jushell_result_status(validation) == JUSHELL_STATUS_OK) {
                jushell_result_fail(
                    validation,
                    validation_status,
                    "node validation failed");
            }
            (void)jushell_result_set_path(
                validation, jushell_path_text(path));
            jushell_tree_destroy(working);
            return validation;
        }
        jushell_result_destroy(validation);
    }
    {
        jushell_tree_node **position = &parent->children;
        while (*position != node) {
            position = &(*position)->next;
        }
        *position = node->next;
        node->next = NULL;
        jushell_tree_node_destroy(node);
    }
    jushell_tree_node_destroy(tree->root);
    tree->root = working->root;
    working->root = NULL;
    jushell_tree_destroy(working);
    result = jushell_result_new(JUSHELL_STATUS_OK, "path deleted");
    (void)jushell_result_set_path(result, jushell_path_text(path));
    return result;
}

static jushell_tree_node *
jushell_tree_resolve(
    jushell_tree_node *root,
    const jushell_path *path)
{
    jushell_tree_node *node = root;
    const char *error = NULL;
    jushell_result *walk_result;
    if (root == NULL || path == NULL) {
        return NULL;
    }
    walk_result = jushell_tree_walk(&node, path, false, &error);
    if (jushell_result_status(walk_result) != JUSHELL_STATUS_OK) {
        jushell_result_destroy(walk_result);
        return NULL;
    }
    jushell_result_destroy(walk_result);
    return node;
}

const jushell_value *
jushell_tree_get(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result)
{
    jushell_tree_node *node;
    if (result != NULL) {
        *result = NULL;
    }
    node = tree == NULL
               ? NULL
               : jushell_tree_resolve(tree->root, path);
    if (node == NULL || node->schema->kind != JUSHELL_NODE_LEAF ||
        node->value == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH,
                "path does not name an existing leaf");
            (void)jushell_result_set_path(
                *result, jushell_path_text(path));
        }
        return NULL;
    }
    if (result != NULL) {
        *result = jushell_result_new(JUSHELL_STATUS_OK, "value found");
    }
    return node->value;
}

bool
jushell_tree_contains(const jushell_tree *tree, const jushell_path *path)
{
    jushell_tree_node *node;
    if (tree == NULL || path == NULL) {
        return false;
    }
    node = jushell_tree_resolve(tree->root, path);
    return node != NULL;
}

jushell_node_kind
jushell_tree_kind_at(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result)
{
    jushell_tree_node *node;
    if (result != NULL) {
        *result = NULL;
    }
    node = tree == NULL
               ? NULL
               : jushell_tree_resolve(tree->root, path);
    if (node == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH, "path does not exist");
            (void)jushell_result_set_path(
                *result, jushell_path_text(path));
        }
        return 0;
    }
    if (result != NULL) {
        *result = jushell_result_new(JUSHELL_STATUS_OK, "path found");
    }
    return node->schema->kind;
}

jushell_leaf_type
jushell_tree_leaf_type_at(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result)
{
    const jushell_node_desc *schema;
    size_t segment_count;
    if (result != NULL) {
        *result = NULL;
    }
    segment_count = path == NULL ? 0 : jushell_path_segment_count(path);
    schema = tree == NULL ? NULL : tree->schema;
    for (size_t i = 0; schema != NULL && i < segment_count; ++i) {
        const char *segment = jushell_path_segment(path, i);
        if (schema->kind == JUSHELL_NODE_OBJECT) {
            schema = jushell_schema_child_named(schema, segment);
        } else if (schema->kind == JUSHELL_NODE_MAP) {
            schema = schema->dynamic_child;
        } else if (schema->kind == JUSHELL_NODE_LIST) {
            schema = schema->list_item;
        } else {
            schema = NULL;
        }
    }
    if (schema == NULL || schema->kind != JUSHELL_NODE_LEAF) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH,
                "path does not name a leaf");
            (void)jushell_result_set_path(
                *result, jushell_path_text(path));
        }
        return 0;
    }
    if (result != NULL) {
        *result = jushell_result_new(
            JUSHELL_STATUS_OK, "leaf type found");
    }
    return schema->leaf_type;
}

const char *
jushell_tree_child_name_at(
    const jushell_tree *tree,
    const jushell_path *path,
    size_t index)
{
    jushell_tree_node *node;
    if (tree == NULL || path == NULL) {
        return NULL;
    }
    node = jushell_tree_resolve(tree->root, path);
    if (node == NULL || node->schema->kind == JUSHELL_NODE_LEAF) {
        return NULL;
    }
    for (jushell_tree_node *child = node->children;
         child != NULL;
         child = child->next) {
        if (index == 0) {
            return child->name;
        }
        --index;
    }
    return NULL;
}

const char *
jushell_tree_identity_leaf_at(
    const jushell_tree *tree,
    const jushell_path *path,
    jushell_result **result)
{
    jushell_tree_node *node;

    if (result != NULL) {
        *result = NULL;
    }
    node = tree == NULL
               ? NULL
               : jushell_tree_resolve(tree->root, path);
    if (node == NULL || node->schema->kind != JUSHELL_NODE_LIST ||
        node->schema->identity_leaf == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_PATH,
                "path does not name a named list");
            (void)jushell_result_set_path(
                *result, path == NULL ? NULL : jushell_path_text(path));
        }
        return NULL;
    }
    if (result != NULL) {
        *result = jushell_result_new(
            JUSHELL_STATUS_OK, "named list identity found");
    }
    return node->schema->identity_leaf;
}

typedef struct jushell_tree_json_path_builder {
    char **segments;
    size_t count;
    size_t capacity;
} jushell_tree_json_path_builder;

static bool
jushell_tree_json_path_append(
    jushell_tree_json_path_builder *builder,
    const char *segment)
{
    if (builder->count == builder->capacity) {
        size_t next_capacity =
            builder->capacity == 0 ? 8 : builder->capacity * 2;
        char **next = realloc(
            builder->segments, next_capacity * sizeof(*next));
        if (next == NULL) {
            return false;
        }
        builder->segments = next;
        builder->capacity = next_capacity;
    }
    builder->segments[builder->count] = (char *)segment;
    ++builder->count;
    return true;
}

static jushell_path *
jushell_tree_json_path_current(
    const jushell_tree_json_path_builder *builder,
    jushell_result **result)
{
    return jushell_path_from_segments(
        (const char *const *)builder->segments,
        builder->count,
        result);
}

static json_object *
jushell_tree_value_json(const jushell_value *value)
{
    if (value == NULL) {
        return NULL;
    }
    switch (jushell_value_type(value)) {
    case JUSHELL_LEAF_STRING:
    case JUSHELL_LEAF_ENUM: {
        size_t length = 0;
        const char *text = jushell_value_as_string(value, &length);
        return text != NULL && length <= INT_MAX
                   ? json_object_new_string_len(text, (int)length)
                   : NULL;
    }
    case JUSHELL_LEAF_INT64:
        return json_object_new_int64(jushell_value_as_int64(value));
    case JUSHELL_LEAF_UINT64:
        return json_object_new_uint64(jushell_value_as_uint64(value));
    case JUSHELL_LEAF_DOUBLE:
        return json_object_new_double(jushell_value_as_double(value));
    case JUSHELL_LEAF_BOOL:
        return json_object_new_boolean(jushell_value_as_bool(value));
    default:
        return NULL;
    }
}

static json_object *
jushell_tree_node_json(
    const jushell_tree *tree,
    jushell_tree_json_path_builder *path_builder,
    jushell_result **result)
{
    jushell_path *path = NULL;
    jushell_result *query_result = NULL;
    jushell_node_kind kind;
    json_object *container;
    size_t index = 0;
    const char *child_name;

    path = jushell_tree_json_path_current(path_builder, &query_result);
    if (path == NULL) {
        if (result != NULL) {
            *result = query_result;
        } else {
            jushell_result_destroy(query_result);
        }
        return NULL;
    }
    kind = jushell_tree_kind_at(tree, path, &query_result);
    if (kind == 0) {
        jushell_path_destroy(path);
        if (result != NULL) {
            *result = query_result;
        } else {
            jushell_result_destroy(query_result);
        }
        return NULL;
    }
    jushell_result_destroy(query_result);
    if (kind == JUSHELL_NODE_LEAF) {
        const jushell_value *value =
            jushell_tree_get(tree, path, &query_result);
        json_object *serialized;

        jushell_path_destroy(path);
        if (value == NULL) {
            if (result != NULL) {
                *result = query_result;
            } else {
                jushell_result_destroy(query_result);
            }
            return NULL;
        }
        jushell_result_destroy(query_result);
        serialized = jushell_tree_value_json(value);
        if (serialized == NULL && result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "configuration value could not be serialized");
        }
        return serialized;
    }
    container =
        kind == JUSHELL_NODE_LIST
            ? json_object_new_array()
            : json_object_new_object();
    if (container == NULL) {
        jushell_path_destroy(path);
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    while ((child_name = jushell_tree_child_name_at(
                tree, path, index)) != NULL) {
        json_object *child;
        if (!jushell_tree_json_path_append(path_builder, child_name)) {
            json_object_put(container);
            jushell_path_destroy(path);
            if (result != NULL) {
                *result = jushell_result_new(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            return NULL;
        }
        child = jushell_tree_node_json(tree, path_builder, result);
        --path_builder->count;
        if (child == NULL) {
            json_object_put(container);
            jushell_path_destroy(path);
            return NULL;
        }
        if (kind == JUSHELL_NODE_LIST) {
            if (json_object_array_add(container, child) != 0) {
                json_object_put(child);
                json_object_put(container);
                jushell_path_destroy(path);
                if (result != NULL) {
                    *result = jushell_result_new(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                return NULL;
            }
        } else {
            json_object_object_add(container, child_name, child);
        }
        ++index;
    }
    jushell_path_destroy(path);
    return container;
}

static json_object *
jushell_tree_json_object(
    const jushell_tree *tree,
    jushell_result **result)
{
    jushell_tree_json_path_builder path_builder = {NULL, 0, 0};
    json_object *configuration =
        jushell_tree_node_json(tree, &path_builder, result);

    free(path_builder.segments);
    return configuration;
}

static bool
jushell_tree_json_has_type(json_object *object, json_type expected)
{
    return object != NULL && json_object_get_type(object) == expected;
}

static bool
jushell_tree_json_string(
    json_object *object,
    const char **text,
    size_t *length)
{
    if (!jushell_tree_json_has_type(object, json_type_string)) {
        return false;
    }
    *text = json_object_get_string(object);
    *length = (size_t)json_object_get_string_len(object);
    return *text != NULL;
}

static jushell_value *
jushell_tree_value_from_json(
    const jushell_node_desc *schema,
    json_object *object)
{
    switch (schema->leaf_type) {
    case JUSHELL_LEAF_STRING: {
        const char *text;
        size_t length;
        if (!jushell_tree_json_string(object, &text, &length)) {
            return NULL;
        }
        return jushell_value_string(text, length, NULL);
    }
    case JUSHELL_LEAF_ENUM: {
        const char *text;
        size_t length;
        if (!jushell_tree_json_string(object, &text, &length)) {
            return NULL;
        }
        return jushell_value_enum(text, length, NULL);
    }
    case JUSHELL_LEAF_INT64:
        if (!jushell_tree_json_has_type(object, json_type_int)) {
            return NULL;
        }
        return jushell_value_int64(
            json_object_get_int64(object), NULL);
    case JUSHELL_LEAF_UINT64:
        if (!jushell_tree_json_has_type(object, json_type_int)) {
            return NULL;
        }
        return jushell_value_uint64(
            json_object_get_uint64(object), NULL);
    case JUSHELL_LEAF_DOUBLE: {
        double value;
        if (!jushell_tree_json_has_type(object, json_type_double) &&
            !jushell_tree_json_has_type(object, json_type_int)) {
            return NULL;
        }
        value = json_object_get_double(object);
        if (!isfinite(value)) {
            return NULL;
        }
        return jushell_value_double(value, NULL);
    }
    case JUSHELL_LEAF_BOOL:
        if (!jushell_tree_json_has_type(object, json_type_boolean)) {
            return NULL;
        }
        return jushell_value_bool(
            json_object_get_boolean(object), NULL);
    default:
        return NULL;
    }
}

static bool
jushell_tree_json_restore(
    jushell_tree *tree,
    const jushell_node_desc *schema,
    json_object *object,
    jushell_tree_json_path_builder *path_builder,
    jushell_result **result)
{
    if (schema->kind == JUSHELL_NODE_LEAF) {
        jushell_path *path;
        jushell_value *value =
            jushell_tree_value_from_json(schema, object);
        jushell_result *mutation;

        if (value == NULL) {
            if (result != NULL) {
                *result = jushell_result_new(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "configuration leaf has the wrong value type");
            }
            return false;
        }
        path = jushell_tree_json_path_current(path_builder, result);
        if (path == NULL) {
            jushell_value_destroy(value);
            return false;
        }
        mutation = jushell_tree_set(tree, path, value);
        jushell_path_destroy(path);
        jushell_value_destroy(value);
        if (jushell_result_status(mutation) != JUSHELL_STATUS_OK) {
            jushell_result_destroy(mutation);
            if (result != NULL) {
                *result = jushell_result_new(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "configuration leaf could not be restored");
            }
            return false;
        }
        jushell_result_destroy(mutation);
        return true;
    }

    {
        jushell_path *path =
            jushell_tree_json_path_current(path_builder, result);
        jushell_result *mutation;

        if (path == NULL) {
            return false;
        }
        if (path_builder->count != 0) {
            mutation = jushell_tree_edit(tree, path);
            if (jushell_result_status(mutation) != JUSHELL_STATUS_OK) {
                jushell_result_destroy(mutation);
                jushell_path_destroy(path);
                if (result != NULL) {
                    *result = jushell_result_new(
                        JUSHELL_STATUS_STATE_CORRUPT,
                        "configuration container could not be restored");
                }
                return false;
            }
            jushell_result_destroy(mutation);
        }
        jushell_path_destroy(path);
    }

    if (schema->kind == JUSHELL_NODE_LIST) {
        size_t item_count;
        if (!jushell_tree_json_has_type(object, json_type_array)) {
            if (result != NULL) {
                *result = jushell_result_new(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "configuration list is not an array");
            }
            return false;
        }
        item_count = json_object_array_length(object);
        for (size_t i = 0; i < item_count; ++i) {
            json_object *item = json_object_array_get_idx(object, i);
            json_object *identity_object;
            const char *identity;
            size_t identity_length;

            if (!jushell_tree_json_has_type(item, json_type_object) ||
                !json_object_object_get_ex(
                    item,
                    schema->identity_leaf,
                    &identity_object) ||
                !jushell_tree_json_string(
                    identity_object,
                    &identity,
                    &identity_length) ||
                identity_length == 0 ||
                memchr(identity, '\0', identity_length) != NULL) {
                if (result != NULL) {
                    *result = jushell_result_new(
                        JUSHELL_STATUS_STATE_CORRUPT,
                        "configuration list item has no valid identity");
                }
                return false;
            }
            if (!jushell_tree_json_path_append(path_builder, identity)) {
                if (result != NULL) {
                    *result = jushell_result_new(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                return false;
            }
            {
                jushell_path *item_path = jushell_path_from_segments(
                    (const char *const *)path_builder->segments,
                    path_builder->count,
                    result);
                bool duplicate;
                if (item_path == NULL) {
                    return false;
                }
                duplicate = jushell_tree_contains(tree, item_path);
                jushell_path_destroy(item_path);
                if (duplicate) {
                    if (result != NULL) {
                        *result = jushell_result_new(
                            JUSHELL_STATUS_STATE_CORRUPT,
                            "configuration list identity is duplicated");
                    }
                    return false;
                }
            }
            if (!jushell_tree_json_restore(
                    tree,
                    schema->list_item,
                    item,
                    path_builder,
                    result)) {
                return false;
            }
            --path_builder->count;
        }
        return true;
    }

    if (!jushell_tree_json_has_type(object, json_type_object)) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_STATE_CORRUPT,
                "configuration container is not an object");
        }
        return false;
    }

    {
        json_object_object_foreach(object, key, child) {
            const jushell_node_desc *child_schema =
                schema->kind == JUSHELL_NODE_OBJECT
                    ? jushell_schema_child_named(schema, key)
                    : schema->dynamic_child;

            if (child_schema == NULL ||
                !jushell_tree_json_path_append(path_builder, key)) {
                if (result != NULL) {
                    *result = jushell_result_new(
                        JUSHELL_STATUS_STATE_CORRUPT,
                        "configuration contains an unknown field");
                }
                return false;
            }
            if (!jushell_tree_json_restore(
                    tree,
                    child_schema,
                    child,
                    path_builder,
                    result)) {
                return false;
            }
            --path_builder->count;
        }
    }
    return true;
}

char *
jushell_tree_to_json(
    const jushell_tree *tree,
    size_t *length,
    jushell_result **result)
{
    json_object *configuration;
    const char *serialized;
    size_t serialized_length;
    char *copy;

    if (result != NULL) {
        *result = NULL;
    }
    if (length != NULL) {
        *length = 0;
    }
    if (tree == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_VALUE,
                "configuration tree is required");
        }
        return NULL;
    }
    configuration = jushell_tree_json_object(tree, result);
    if (configuration == NULL) {
        return NULL;
    }
    serialized = json_object_to_json_string_ext(
        configuration, JSON_C_TO_STRING_PLAIN);
    if (serialized == NULL) {
        json_object_put(configuration);
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "configuration JSON formatting failed");
        }
        return NULL;
    }
    serialized_length = strlen(serialized);
    copy = malloc(serialized_length + 1);
    if (copy == NULL) {
        json_object_put(configuration);
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    memcpy(copy, serialized, serialized_length + 1);
    json_object_put(configuration);
    if (length != NULL) {
        *length = serialized_length;
    }
    return copy;
}

jushell_tree *
jushell_tree_from_json(
    const jushell_node_desc *schema,
    const char *bytes,
    size_t length,
    jushell_result **result)
{
    char *terminated;
    json_tokener *tokener;
    json_object *parsed;
    enum json_tokener_error parse_error;
    jushell_tree_json_path_builder path_builder = {NULL, 0, 0};
    jushell_tree *tree;

    if (result != NULL) {
        *result = NULL;
    }
    if (schema == NULL || bytes == NULL || length > INT_MAX ||
        memchr(bytes, '\0', length) != NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INVALID_VALUE,
                "configuration JSON arguments are invalid");
        }
        return NULL;
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    memcpy(terminated, bytes, length);
    terminated[length] = '\0';
    tokener = json_tokener_new();
    if (tokener == NULL) {
        free(terminated);
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    parsed = json_tokener_parse_ex(tokener, terminated, (int)length);
    parse_error = json_tokener_get_error(tokener);
    if (parse_error != json_tokener_success ||
        json_tokener_get_parse_end(tokener) != length ||
        !jushell_tree_json_has_type(parsed, json_type_object)) {
        json_tokener_free(tokener);
        json_object_put(parsed);
        free(terminated);
        if (result != NULL) {
            *result = jushell_result_new(
                JUSHELL_STATUS_STATE_CORRUPT,
                "configuration JSON is malformed");
        }
        return NULL;
    }
    json_tokener_free(tokener);
    free(terminated);
    tree = jushell_tree_create(schema, result);
    if (tree == NULL) {
        json_object_put(parsed);
        return NULL;
    }
    if (!jushell_tree_json_restore(
            tree, schema, parsed, &path_builder, result)) {
        free(path_builder.segments);
        jushell_tree_destroy(tree);
        json_object_put(parsed);
        return NULL;
    }
    free(path_builder.segments);
    json_object_put(parsed);
    return tree;
}

void
jushell_tree_destroy(jushell_tree *tree)
{
    if (tree == NULL) {
        return;
    }
    jushell_tree_node_destroy(tree->root);
    free(tree);
}
#endif

#endif
