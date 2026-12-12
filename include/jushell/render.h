#ifndef JUSHELL_RENDER_H
#define JUSHELL_RENDER_H

#include <jushell/revision.h>

typedef enum jushell_render_style {
    JUSHELL_RENDER_HIERARCHY = 1,
    JUSHELL_RENDER_SET = 2
} jushell_render_style;

/*
 * Renders the Configuration Tree below root. A null root selects the tree
 * root. The returned string must be released with
 * jushell_render_string_destroy(); length excludes its NUL terminator when
 * supplied.
 */
JUSHELL_PUBLIC char *
jushell_render_tree(
    const jushell_tree *tree,
    const jushell_path *root,
    jushell_render_style style,
    size_t *length,
    jushell_result **result);

/*
 * Renders Revision History newest first. The current Revision is marked with
 * "* "; prior Revisions use two leading spaces. Host metadata is summarized
 * to its top-level scalar fields; nested objects and arrays are abbreviated.
 * The structured history API provides the full metadata.
 */
JUSHELL_PUBLIC char *
jushell_render_history(
    const jushell_revision_history *history,
    size_t *length,
    jushell_result **result);

/*
 * Renders a structured result and its warnings. Strings use JSON-style
 * escaping so the output remains one diagnostic record per field.
 */
JUSHELL_PUBLIC char *
jushell_render_result(
    const jushell_result *structured_result,
    size_t *length,
    jushell_result **result);

/*
 * Releases any string returned by the rendering APIs in this header.
 */
JUSHELL_PUBLIC void
jushell_render_string_destroy(char *text);

#if defined(JUSHELL_RENDER_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#include <json-c/json.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct jushell_render_buffer {
    char *bytes;
    size_t length;
    size_t capacity;
} jushell_render_buffer;

typedef struct jushell_render_path {
    const char **segments;
    size_t count;
    size_t capacity;
} jushell_render_path;

static bool
jushell_render_buffer_reserve(
    jushell_render_buffer *buffer,
    size_t additional)
{
    size_t required;
    size_t capacity;
    char *bytes;

    if (additional > SIZE_MAX - buffer->length - 1) {
        return false;
    }
    required = buffer->length + additional + 1;
    if (required <= buffer->capacity) {
        return true;
    }
    capacity = buffer->capacity == 0 ? 64 : buffer->capacity;
    while (capacity < required) {
        if (capacity > SIZE_MAX / 2) {
            capacity = required;
            break;
        }
        capacity *= 2;
    }
    bytes = realloc(buffer->bytes, capacity);
    if (bytes == NULL) {
        return false;
    }
    buffer->bytes = bytes;
    buffer->capacity = capacity;
    return true;
}

static bool
jushell_render_append_bytes(
    jushell_render_buffer *buffer,
    const char *bytes,
    size_t length)
{
    if (!jushell_render_buffer_reserve(buffer, length)) {
        return false;
    }
    if (length != 0) {
        memcpy(buffer->bytes + buffer->length, bytes, length);
    }
    buffer->length += length;
    buffer->bytes[buffer->length] = '\0';
    return true;
}

static bool
jushell_render_append_text(
    jushell_render_buffer *buffer,
    const char *text)
{
    return jushell_render_append_bytes(buffer, text, strlen(text));
}

static bool
jushell_render_append_indent(
    jushell_render_buffer *buffer,
    size_t depth)
{
    for (size_t i = 0; i < depth; ++i) {
        if (!jushell_render_append_text(buffer, "    ")) {
            return false;
        }
    }
    return true;
}

static bool
jushell_render_append_json_string(
    jushell_render_buffer *buffer,
    const char *text,
    size_t length)
{
    static const char hex[] = "0123456789abcdef";

    if (!jushell_render_append_text(buffer, "\"")) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        unsigned char byte = (unsigned char)text[i];
        const char *escape = NULL;
        char unicode_escape[6];

        switch (byte) {
        case '"':
            escape = "\\\"";
            break;
        case '\\':
            escape = "\\\\";
            break;
        case '\b':
            escape = "\\b";
            break;
        case '\f':
            escape = "\\f";
            break;
        case '\n':
            escape = "\\n";
            break;
        case '\r':
            escape = "\\r";
            break;
        case '\t':
            escape = "\\t";
            break;
        default:
            break;
        }
        if (escape != NULL) {
            if (!jushell_render_append_text(buffer, escape)) {
                return false;
            }
        } else if (byte < 0x20) {
            unicode_escape[0] = '\\';
            unicode_escape[1] = 'u';
            unicode_escape[2] = '0';
            unicode_escape[3] = '0';
            unicode_escape[4] = hex[byte >> 4];
            unicode_escape[5] = hex[byte & 0x0f];
            if (!jushell_render_append_bytes(
                    buffer, unicode_escape, sizeof(unicode_escape))) {
                return false;
            }
        } else if (!jushell_render_append_bytes(
                       buffer, (const char *)&text[i], 1)) {
            return false;
        }
    }
    return jushell_render_append_text(buffer, "\"");
}

static int
jushell_render_metadata_key_compare(
    const void *left,
    const void *right)
{
    const char *const *left_key = left;
    const char *const *right_key = right;

    return strcmp(*left_key, *right_key);
}

static bool
jushell_render_append_metadata_summary(
    jushell_render_buffer *buffer,
    const char *metadata,
    size_t length,
    jushell_result **result)
{
    json_tokener *tokener = NULL;
    json_object *object = NULL;
    char **keys = NULL;
    char *copy = NULL;
    size_t key_count;
    size_t key_index = 0;
    bool appended = false;

    if (metadata == NULL || length > INT_MAX) {
        goto done;
    }
    copy = malloc(length + 1);
    if (copy == NULL) {
        goto done;
    }
    memcpy(copy, metadata, length);
    copy[length] = '\0';
    tokener = json_tokener_new_ex(32);
    if (tokener == NULL) {
        goto done;
    }
    object = json_tokener_parse_ex(tokener, copy, (int)length);
    if (object == NULL ||
        json_tokener_get_error(tokener) != json_tokener_success ||
        json_object_get_type(object) != json_type_object ||
        json_tokener_get_parse_end(tokener) != length) {
        goto done;
    }
    key_count = json_object_object_length(object);
    keys = key_count == 0 ? NULL : calloc(key_count, sizeof(*keys));
    if (key_count != 0 && keys == NULL) {
        goto done;
    }
    json_object_object_foreach(object, key, value) {
        (void)value;
        keys[key_index++] = key;
    }
    if (key_index != key_count) {
        goto done;
    }
    if (key_count > 1) {
        qsort(
            keys,
            key_count,
            sizeof(*keys),
            jushell_render_metadata_key_compare);
    }
    if (!jushell_render_append_text(buffer, "{")) {
        goto done;
    }
    for (size_t i = 0; i < key_count; ++i) {
        json_object *value = NULL;
        enum json_type type;
        const char *serialized;

        if (!json_object_object_get_ex(object, keys[i], &value) ||
            value == NULL) {
            goto done;
        }
        type = json_object_get_type(value);
        if ((i != 0 && !jushell_render_append_text(buffer, ",")) ||
            !jushell_render_append_json_string(
                buffer, keys[i], strlen(keys[i])) ||
            !jushell_render_append_text(buffer, ":")) {
            goto done;
        }
        if (type == json_type_object) {
            if (!jushell_render_append_text(buffer, "\"{...}\"")) {
                goto done;
            }
        } else if (type == json_type_array) {
            if (!jushell_render_append_text(buffer, "\"[...]\"")) {
                goto done;
            }
        } else {
            serialized = json_object_to_json_string_ext(
                value, JSON_C_TO_STRING_PLAIN);
            if (serialized == NULL ||
                !jushell_render_append_text(buffer, serialized)) {
                goto done;
            }
        }
    }
    appended = jushell_render_append_text(buffer, "}");

done:
    free(keys);
    if (object != NULL) {
        json_object_put(object);
    }
    if (tokener != NULL) {
        json_tokener_free(tokener);
    }
    free(copy);
    if (!appended && result != NULL) {
        *result = jushell_result_create(
            JUSHELL_STATUS_INTERNAL_ERROR,
            "revision history metadata could not be summarized");
    }
    return appended;
}

static bool
jushell_render_name_needs_quotes(const char *name)
{
    for (const unsigned char *byte = (const unsigned char *)name;
         *byte != '\0'; ++byte) {
        if (*byte <= 0x20 || *byte == '"' || *byte == '\'' ||
            *byte == '\\' || *byte == '{' || *byte == '}' ||
            *byte == ';' || *byte == '|') {
            return true;
        }
    }
    return false;
}

static bool
jushell_render_append_name(
    jushell_render_buffer *buffer,
    const char *name)
{
    if (jushell_render_name_needs_quotes(name)) {
        return jushell_render_append_json_string(buffer, name, strlen(name));
    }
    return jushell_render_append_text(buffer, name);
}

static bool
jushell_render_append_token(
    jushell_render_buffer *buffer,
    const char *token)
{
    size_t length = strlen(token);
    bool quoted = false;

    for (size_t i = 0; i < length; ++i) {
        unsigned char byte = (unsigned char)token[i];

        if (byte == '\n' || byte == '\r') {
            return false;
        }
        if (byte <= 0x20 || byte == '"' || byte == '\'' ||
            byte == '\\' || byte == '|') {
            quoted = true;
        }
    }
    if (!quoted) {
        return jushell_render_append_bytes(buffer, token, length);
    }
    if (!jushell_render_append_text(buffer, "\"")) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if ((token[i] == '"' || token[i] == '\\') &&
            !jushell_render_append_text(buffer, "\\")) {
            return false;
        }
        if (!jushell_render_append_bytes(buffer, &token[i], 1)) {
            return false;
        }
    }
    return jushell_render_append_text(buffer, "\"");
}

static bool
jushell_render_append_input_string(
    jushell_render_buffer *buffer,
    const char *text,
    size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        unsigned char byte = (unsigned char)text[i];

        if (byte == '\0' || byte == '\n' || byte == '\r') {
            return false;
        }
    }
    if (!jushell_render_append_text(buffer, "\"")) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if ((text[i] == '"' || text[i] == '\\') &&
            !jushell_render_append_text(buffer, "\\")) {
            return false;
        }
        if (!jushell_render_append_bytes(buffer, &text[i], 1)) {
            return false;
        }
    }
    return jushell_render_append_text(buffer, "\"");
}

static bool
jushell_render_append_value(
    jushell_render_buffer *buffer,
    const jushell_value *value)
{
    char text[64];
    int written;
    const char *string;
    size_t length;

    switch (jushell_value_type(value)) {
    case JUSHELL_LEAF_STRING:
        string = jushell_value_as_string(value, &length);
        return string != NULL &&
               jushell_render_append_json_string(buffer, string, length);
    case JUSHELL_LEAF_ENUM:
        string = jushell_value_as_string(value, &length);
        return string != NULL &&
               jushell_render_append_bytes(buffer, string, length);
    case JUSHELL_LEAF_INT64:
        written = snprintf(
            text,
            sizeof(text),
            "%lld",
            (long long)jushell_value_as_int64(value));
        break;
    case JUSHELL_LEAF_UINT64:
        written = snprintf(
            text,
            sizeof(text),
            "%llu",
            (unsigned long long)jushell_value_as_uint64(value));
        break;
    case JUSHELL_LEAF_DOUBLE:
        {
            json_object *number =
                json_object_new_double(jushell_value_as_double(value));
            const char *serialized;
            bool appended;

            if (number == NULL) {
                return false;
            }
            serialized = json_object_to_json_string_ext(
                number, JSON_C_TO_STRING_PLAIN);
            appended =
                serialized != NULL &&
                jushell_render_append_text(buffer, serialized);
            json_object_put(number);
            return appended;
        }
    case JUSHELL_LEAF_BOOL:
        return jushell_render_append_text(
            buffer, jushell_value_as_bool(value) ? "true" : "false");
    default:
        return false;
    }
    return written > 0 &&
           (size_t)written < sizeof(text) &&
           jushell_render_append_bytes(buffer, text, (size_t)written);
}

static bool
jushell_render_append_set_value(
    jushell_render_buffer *buffer,
    const jushell_value *value)
{
    const char *string;
    size_t length;

    switch (jushell_value_type(value)) {
    case JUSHELL_LEAF_STRING:
        string = jushell_value_as_string(value, &length);
        return string != NULL &&
               jushell_render_append_input_string(buffer, string, length);
    case JUSHELL_LEAF_ENUM:
        string = jushell_value_as_string(value, &length);
        return string != NULL &&
               (memchr(string, '\0', length) == NULL) &&
               jushell_render_append_token(buffer, string);
    default:
        return jushell_render_append_value(buffer, value);
    }
}

static bool
jushell_render_path_push(
    jushell_render_path *path,
    const char *segment)
{
    if (path->count == path->capacity) {
        size_t capacity = path->capacity == 0 ? 8 : path->capacity * 2;
        const char **segments;

        if (capacity < path->capacity ||
            capacity > SIZE_MAX / sizeof(*segments)) {
            return false;
        }
        segments = realloc(path->segments, capacity * sizeof(*segments));
        if (segments == NULL) {
            return false;
        }
        path->segments = segments;
        path->capacity = capacity;
    }
    path->segments[path->count++] = segment;
    return true;
}

static bool
jushell_render_hierarchy_node(
    const jushell_tree *tree,
    jushell_render_path *segments,
    const char *name,
    size_t depth,
    bool root,
    const char *identity_leaf_name,
    jushell_render_buffer *buffer,
    jushell_result **result)
{
    jushell_path *path =
        jushell_path_from_segments(segments->segments, segments->count, NULL);
    jushell_node_kind kind;
    jushell_result *query_result = NULL;

    if (path == NULL) {
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    kind = jushell_tree_kind_at(tree, path, &query_result);
    if (jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
        if (result != NULL) {
            *result = query_result;
            query_result = NULL;
        }
        jushell_result_destroy(query_result);
        jushell_path_destroy(path);
        return false;
    }
    jushell_result_destroy(query_result);
    query_result = NULL;

    if (kind == JUSHELL_NODE_LEAF) {
        const jushell_value *value = jushell_tree_get(tree, path, &query_result);
        bool appended;

        if (value == NULL ||
            jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
            if (result != NULL) {
                *result = query_result;
                query_result = NULL;
            }
            jushell_result_destroy(query_result);
            jushell_path_destroy(path);
            return false;
        }
        appended = jushell_render_append_indent(buffer, depth) &&
                   jushell_render_append_name(buffer, name) &&
                   jushell_render_append_text(buffer, " ") &&
                   jushell_render_append_value(buffer, value) &&
                   jushell_render_append_text(buffer, ";\n");
        jushell_result_destroy(query_result);
        jushell_path_destroy(path);
        return appended;
    }

    if (!root) {
        if (!jushell_render_append_indent(buffer, depth) ||
            !jushell_render_append_name(buffer, name) ||
            !jushell_render_append_text(buffer, " {\n")) {
            jushell_path_destroy(path);
            return false;
        }
        ++depth;
    }
    {
        const char *list_identity_leaf = NULL;

        if (kind == JUSHELL_NODE_LIST) {
            list_identity_leaf =
                jushell_tree_identity_leaf_at(tree, path, &query_result);
            if (list_identity_leaf == NULL ||
                jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
                if (result != NULL) {
                    *result = query_result;
                    query_result = NULL;
                }
                jushell_result_destroy(query_result);
                jushell_path_destroy(path);
                return false;
            }
            jushell_result_destroy(query_result);
            query_result = NULL;
        }
    for (size_t i = 0;; ++i) {
        const char *child_name =
            jushell_tree_child_name_at(tree, path, i);
        bool rendered;

        if (child_name == NULL) {
            break;
        }
        if (identity_leaf_name != NULL &&
            strcmp(child_name, identity_leaf_name) == 0) {
            continue;
        }
        if (!jushell_render_path_push(segments, child_name)) {
            jushell_path_destroy(path);
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            return false;
        }
        rendered = jushell_render_hierarchy_node(
            tree,
            segments,
            child_name,
            depth,
            false,
            list_identity_leaf,
            buffer,
            result);
        --segments->count;
        if (!rendered) {
            jushell_path_destroy(path);
            return false;
        }
    }
    }
    if (!root) {
        --depth;
        if (!jushell_render_append_indent(buffer, depth) ||
            !jushell_render_append_text(buffer, "}\n")) {
            jushell_path_destroy(path);
            return false;
        }
    }
    jushell_path_destroy(path);
    return true;
}

static bool
jushell_render_set_node(
    const jushell_tree *tree,
    jushell_render_path *segments,
    const char *identity_leaf_name,
    jushell_render_buffer *buffer,
    jushell_result **result)
{
    jushell_path *path =
        jushell_path_from_segments(segments->segments, segments->count, NULL);
    jushell_node_kind kind;
    jushell_result *query_result = NULL;

    if (path == NULL) {
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    kind = jushell_tree_kind_at(tree, path, &query_result);
    if (jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
        if (result != NULL) {
            *result = query_result;
            query_result = NULL;
        }
        jushell_result_destroy(query_result);
        jushell_path_destroy(path);
        return false;
    }
    jushell_result_destroy(query_result);
    query_result = NULL;

    if (kind == JUSHELL_NODE_LEAF) {
        const jushell_value *value = jushell_tree_get(tree, path, &query_result);
        bool appended;

        if (value == NULL ||
            jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
            if (result != NULL) {
                *result = query_result;
                query_result = NULL;
            }
            jushell_result_destroy(query_result);
            jushell_path_destroy(path);
            return false;
        }
        appended = jushell_render_append_text(buffer, "set");
        for (size_t i = 0; appended && i < segments->count; ++i) {
            appended =
                jushell_render_append_text(buffer, " ") &&
                jushell_render_append_token(buffer, segments->segments[i]);
        }
        if (appended) {
            appended =
                jushell_render_append_text(buffer, " ") &&
                jushell_render_append_set_value(buffer, value);
        }
        if (appended) {
            appended = jushell_render_append_text(buffer, "\n");
        }
        jushell_result_destroy(query_result);
        jushell_path_destroy(path);
        if (!appended && result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INVALID_VALUE,
                "configuration path or value cannot be rendered "
                "in the input grammar");
        }
        return appended;
    }

    {
        const char *list_identity_leaf = NULL;

        if (kind == JUSHELL_NODE_LIST) {
            list_identity_leaf =
                jushell_tree_identity_leaf_at(tree, path, &query_result);
            if (list_identity_leaf == NULL ||
                jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
                if (result != NULL) {
                    *result = query_result;
                    query_result = NULL;
                }
                jushell_result_destroy(query_result);
                jushell_path_destroy(path);
                return false;
            }
            jushell_result_destroy(query_result);
            query_result = NULL;
        }
        for (size_t i = 0;; ++i) {
            const char *child_name =
                jushell_tree_child_name_at(tree, path, i);
            bool rendered;

            if (child_name == NULL) {
                break;
            }
            if (identity_leaf_name != NULL &&
                strcmp(child_name, identity_leaf_name) == 0) {
                continue;
            }
            if (!jushell_render_path_push(segments, child_name)) {
                jushell_path_destroy(path);
                if (result != NULL) {
                    *result = jushell_result_create(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                return false;
            }
            rendered = jushell_render_set_node(
                tree,
                segments,
                list_identity_leaf,
                buffer,
                result);
            --segments->count;
            if (!rendered) {
                jushell_path_destroy(path);
                return false;
            }
        }
    }
    jushell_path_destroy(path);
    return true;
}

void
jushell_render_string_destroy(char *text)
{
    free(text);
}

char *
jushell_render_tree(
    const jushell_tree *tree,
    const jushell_path *root,
    jushell_render_style style,
    size_t *length,
    jushell_result **result)
{
    jushell_render_buffer buffer = {NULL, 0, 0};
    jushell_render_path segments = {NULL, 0, 0};
    const char *name = NULL;
    const char *identity_leaf_name = NULL;
    bool root_node;
    bool rendered;

    if (result != NULL) {
        *result = NULL;
    }
    if (length != NULL) {
        *length = 0;
    }
    if (tree == NULL || (style != JUSHELL_RENDER_HIERARCHY &&
                         style != JUSHELL_RENDER_SET)) {
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INVALID_VALUE,
                "tree and a valid render style are required");
        }
        return NULL;
    }
    if (root != NULL) {
        for (size_t i = 0; i < jushell_path_segment_count(root); ++i) {
            if (!jushell_render_path_push(
                    &segments, jushell_path_segment(root, i))) {
                if (result != NULL) {
                    *result = jushell_result_create(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                free(segments.segments);
                return NULL;
            }
        }
    }
    if (segments.count != 0) {
        name = segments.segments[segments.count - 1];
    }
    root_node = segments.count == 0;
    if (segments.count != 0) {
        jushell_path *parent = jushell_path_from_segments(
            segments.segments, segments.count - 1, NULL);
        jushell_result *query_result = NULL;
        jushell_node_kind parent_kind;

        if (parent == NULL) {
            free(segments.segments);
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            return NULL;
        }
        parent_kind = jushell_tree_kind_at(tree, parent, &query_result);
        if (jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
            if (result != NULL) {
                *result = query_result;
                query_result = NULL;
            }
            jushell_result_destroy(query_result);
            jushell_path_destroy(parent);
            free(segments.segments);
            return NULL;
        }
        jushell_result_destroy(query_result);
        query_result = NULL;
        if (parent_kind == JUSHELL_NODE_LIST) {
            identity_leaf_name = jushell_tree_identity_leaf_at(
                tree, parent, &query_result);
            if (identity_leaf_name == NULL ||
                jushell_result_status(query_result) != JUSHELL_STATUS_OK) {
                if (result != NULL) {
                    *result = query_result;
                    query_result = NULL;
                }
                jushell_result_destroy(query_result);
                jushell_path_destroy(parent);
                free(segments.segments);
                return NULL;
            }
            jushell_result_destroy(query_result);
        }
        jushell_path_destroy(parent);
    }
    if (style == JUSHELL_RENDER_HIERARCHY) {
        rendered = jushell_render_hierarchy_node(
            tree,
            &segments,
            name,
            0,
            root_node,
            identity_leaf_name,
            &buffer,
            result);
    } else {
        rendered = jushell_render_set_node(
            tree, &segments, identity_leaf_name, &buffer, result);
    }
    free(segments.segments);
    if (!rendered) {
        free(buffer.bytes);
        if (result != NULL && *result == NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INTERNAL_ERROR, "rendering failed");
        }
        return NULL;
    }
    if (buffer.bytes == NULL) {
        buffer.bytes = malloc(1);
        if (buffer.bytes == NULL) {
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            return NULL;
        }
        buffer.bytes[0] = '\0';
    }
    if (length != NULL) {
        *length = buffer.length;
    }
    return buffer.bytes;
}

char *
jushell_render_history(
    const jushell_revision_history *history,
    size_t *length,
    jushell_result **result)
{
    jushell_render_buffer buffer = {NULL, 0, 0};
    size_t count;

    if (result != NULL) {
        *result = NULL;
    }
    if (length != NULL) {
        *length = 0;
    }
    if (history == NULL) {
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INVALID_VALUE, "revision history is required");
        }
        return NULL;
    }
    count = jushell_revision_history_count(history);
    for (size_t i = 0; i < count; ++i) {
        const jushell_history_entry *entry =
            jushell_revision_history_entry(history, i);
        const char *committed_at;
        const char *metadata;
        size_t metadata_length = 0;
        char number[32];
        int written;
        bool appended;

        if (entry == NULL) {
            free(buffer.bytes);
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR,
                    "revision history entry is missing");
            }
            return NULL;
        }
        committed_at = jushell_history_entry_committed_at(entry);
        metadata = jushell_history_entry_metadata(entry, &metadata_length);
        if (committed_at == NULL || metadata == NULL) {
            free(buffer.bytes);
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR,
                    "revision history metadata is missing");
            }
            return NULL;
        }
        appended = jushell_render_append_text(
            &buffer,
            jushell_history_entry_is_current(entry) ? "* id=" : "  id=");
        written = snprintf(
            number,
            sizeof(number),
            "%llu",
            (unsigned long long)jushell_history_entry_revision_id(entry));
        appended = appended && written > 0 &&
                   (size_t)written < sizeof(number) &&
                   jushell_render_append_bytes(
                       &buffer, number, (size_t)written) &&
                   jushell_render_append_text(
                       &buffer, " committed-at=") &&
                   jushell_render_append_text(&buffer, committed_at);
        written = snprintf(
            number,
            sizeof(number),
            "%llu",
            (unsigned long long)jushell_history_entry_parent_id(entry));
        appended = appended && written > 0 &&
                   (size_t)written < sizeof(number) &&
                   jushell_render_append_text(&buffer, " parent=") &&
                   jushell_render_append_bytes(
                       &buffer, number, (size_t)written) &&
                   jushell_render_append_text(&buffer, " metadata=") &&
                   jushell_render_append_metadata_summary(
                       &buffer, metadata, metadata_length, result) &&
                   jushell_render_append_text(&buffer, "\n");
        if (!appended) {
            free(buffer.bytes);
            if (result != NULL && *result == NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            return NULL;
        }
    }
    if (buffer.bytes == NULL) {
        buffer.bytes = malloc(1);
        if (buffer.bytes == NULL) {
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            return NULL;
        }
        buffer.bytes[0] = '\0';
    }
    if (length != NULL) {
        *length = buffer.length;
    }
    return buffer.bytes;
}

char *
jushell_render_result(
    const jushell_result *structured_result,
    size_t *length,
    jushell_result **result)
{
    jushell_render_buffer buffer = {NULL, 0, 0};
    const char *message;
    const char *path;
    const char *status;
    size_t warning_count;
    bool appended;

    if (result != NULL) {
        *result = NULL;
    }
    if (length != NULL) {
        *length = 0;
    }
    if (structured_result == NULL) {
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INVALID_VALUE,
                "structured result is required");
        }
        return NULL;
    }
    switch (jushell_result_status(structured_result)) {
    case JUSHELL_STATUS_OK:
        status = "ok";
        break;
    case JUSHELL_STATUS_NO_CHANGES:
        status = "no-changes";
        break;
    case JUSHELL_STATUS_INVALID_COMMAND:
        status = "invalid-command";
        break;
    case JUSHELL_STATUS_INVALID_PATH:
        status = "invalid-path";
        break;
    case JUSHELL_STATUS_INVALID_VALUE:
        status = "invalid-value";
        break;
    case JUSHELL_STATUS_VALIDATION_FAILED:
        status = "validation-failed";
        break;
    case JUSHELL_STATUS_IO_ERROR:
        status = "io-error";
        break;
    case JUSHELL_STATUS_STATE_LOCKED:
        status = "state-locked";
        break;
    case JUSHELL_STATUS_STATE_CORRUPT:
        status = "state-corrupt";
        break;
    case JUSHELL_STATUS_UNSUPPORTED_STATE_VERSION:
        status = "unsupported-state-version";
        break;
    case JUSHELL_STATUS_APPLY_FAILED:
        status = "apply-failed";
        break;
    case JUSHELL_STATUS_RECOVERY_REQUIRED:
        status = "recovery-required";
        break;
    case JUSHELL_STATUS_REVISION_NOT_FOUND:
        status = "revision-not-found";
        break;
    case JUSHELL_STATUS_INTERNAL_ERROR:
        status = "internal-error";
        break;
    default:
        status = "unknown";
        break;
    }
    appended =
        jushell_render_append_text(&buffer, "status: ") &&
        jushell_render_append_text(&buffer, status) &&
        jushell_render_append_text(&buffer, "\n");
    message = jushell_result_message(structured_result);
    if (appended && message != NULL) {
        appended =
            jushell_render_append_text(&buffer, "message: ") &&
            jushell_render_append_json_string(
                &buffer, message, strlen(message)) &&
            jushell_render_append_text(&buffer, "\n");
    }
    path = jushell_result_path(structured_result);
    if (appended && path != NULL) {
        appended =
            jushell_render_append_text(&buffer, "path: ") &&
            jushell_render_append_json_string(&buffer, path, strlen(path)) &&
            jushell_render_append_text(&buffer, "\n");
    }
    warning_count = jushell_result_warning_count(structured_result);
    for (size_t i = 0; appended && i < warning_count; ++i) {
        const char *warning =
            jushell_result_warning(structured_result, i);

        if (warning == NULL) {
            appended = false;
            break;
        }
        appended =
            jushell_render_append_text(&buffer, "warning: ") &&
            jushell_render_append_json_string(
                &buffer, warning, strlen(warning)) &&
            jushell_render_append_text(&buffer, "\n");
    }
    if (!appended) {
        free(buffer.bytes);
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "structured result rendering failed");
        }
        return NULL;
    }
    if (buffer.bytes == NULL) {
        buffer.bytes = malloc(1);
        if (buffer.bytes == NULL) {
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            return NULL;
        }
        buffer.bytes[0] = '\0';
    }
    if (length != NULL) {
        *length = buffer.length;
    }
    return buffer.bytes;
}
#endif

#endif
