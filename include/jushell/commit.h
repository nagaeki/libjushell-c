#ifndef JUSHELL_COMMIT_H
#define JUSHELL_COMMIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <jushell/state.h>
#include <jushell/tree.h>

typedef struct jushell_commit_context jushell_commit_context;
typedef struct jushell_commit_config jushell_commit_config;
typedef struct jushell_pending_commit jushell_pending_commit;

typedef enum jushell_recovery_decision {
    JUSHELL_RECOVERY_ACCEPT_NEW = 1,
    JUSHELL_RECOVERY_RESTORE_PRIOR = 2
} jushell_recovery_decision;

typedef jushell_status (*jushell_candidate_validator_fn)(
    void *context,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result);

typedef jushell_status (*jushell_apply_fn)(
    void *context,
    jushell_commit_context *commit,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result);

typedef jushell_status (*jushell_finalize_fn)(
    void *context,
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result *result);

typedef jushell_status (*jushell_recovery_fn)(
    void *context,
    jushell_commit_context *commit,
    const jushell_pending_commit *pending,
    jushell_recovery_decision *decision,
    jushell_result *result);

struct jushell_commit_config {
    uint32_t abi_version;
    size_t struct_size;
    const char *state_directory;
    const jushell_node_desc *schema;
    size_t retention_limit;
    jushell_candidate_validator_fn candidate_validator;
    void *candidate_validator_context;
    jushell_apply_fn apply;
    void *apply_context;
    jushell_finalize_fn finalize;
    void *finalize_context;
    jushell_recovery_fn recovery;
    void *recovery_context;
    const void *host_metadata;
    size_t host_metadata_length;
};

/*
 * The Commit Context owns its State Store and writer lock. The Candidate and
 * Committed Configuration handles are read-only and remain valid until the
 * next mutation, recovery, or close.
 */
JUSHELL_PUBLIC jushell_commit_context *
jushell_commit_context_open(
    const jushell_commit_config *config,
    jushell_result **result);

JUSHELL_PUBLIC const jushell_tree *
jushell_commit_context_candidate(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC const jushell_tree *
jushell_commit_context_committed(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC bool
jushell_commit_context_is_dirty(const jushell_commit_context *commit);

/*
 * Zero identifies the virtual empty committed root used by a new State
 * Directory with no current Revision.
 */
JUSHELL_PUBLIC uint64_t
jushell_commit_context_candidate_base_revision(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC uint64_t
jushell_commit_context_current_revision(
    const jushell_commit_context *commit);

/*
 * Commit-owned mutations validate and persist a complete Candidate before it
 * becomes visible through the read-only Candidate handle.
 */
JUSHELL_PUBLIC jushell_result *
jushell_commit_context_set(
    jushell_commit_context *commit,
    const jushell_path *path,
    const jushell_value *value);

JUSHELL_PUBLIC jushell_result *
jushell_commit_context_set_text(
    jushell_commit_context *commit,
    const jushell_path *path,
    const char *value,
    size_t length);

JUSHELL_PUBLIC jushell_result *
jushell_commit_context_edit(
    jushell_commit_context *commit,
    const jushell_path *path);

JUSHELL_PUBLIC jushell_result *
jushell_commit_context_delete(
    jushell_commit_context *commit,
    const jushell_path *path);

JUSHELL_PUBLIC void
jushell_commit_context_close(jushell_commit_context *commit);

#if defined(JUSHELL_COMMIT_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#include <errno.h>
#include <json-c/json.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct jushell_commit_context {
    jushell_state_store *store;
    jushell_tree *candidate;
    jushell_tree *committed;
    const jushell_node_desc *schema;
    size_t retention_limit;
    uint64_t current_revision;
    uint64_t candidate_base_revision;
    bool dirty;
};

static jushell_result *
jushell_commit_error(jushell_status status, const char *message)
{
    return jushell_result_create(status, message);
}

static bool
jushell_commit_config_valid(const jushell_commit_config *config)
{
    return config != NULL &&
           config->abi_version == JUSHELL_ABI_VERSION &&
           config->struct_size >= sizeof(*config) &&
           config->state_directory != NULL &&
           config->state_directory[0] != '\0' &&
           config->schema != NULL;
}

static const jushell_node_desc *
jushell_commit_schema_child(
    const jushell_node_desc *container,
    const char *name)
{
    for (size_t i = 0; i < container->child_count; ++i) {
        if (strcmp(container->children[i].name, name) == 0) {
            return &container->children[i];
        }
    }
    return NULL;
}

typedef struct jushell_commit_path_builder {
    char **segments;
    size_t count;
    size_t capacity;
} jushell_commit_path_builder;

static bool
jushell_commit_path_append(
    jushell_commit_path_builder *builder,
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
jushell_commit_path_current(
    const jushell_commit_path_builder *builder,
    jushell_result **result)
{
    return jushell_path_from_segments(
        (const char *const *)builder->segments,
        builder->count,
        result);
}

static json_object *
jushell_commit_value_json(const jushell_value *value)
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
jushell_commit_node_json(
    const jushell_tree *tree,
    jushell_commit_path_builder *path_builder,
    jushell_result **result)
{
    jushell_path *path = NULL;
    jushell_result *query_result = NULL;
    jushell_node_kind kind;
    json_object *container;
    size_t index = 0;
    const char *child_name;

    path = jushell_commit_path_current(path_builder, &query_result);
    if (path == NULL) {
        if (result != NULL) {
            *result = query_result;
        } else {
            jushell_result_destroy(query_result);
        }
        return NULL;
    }
    kind = jushell_tree_kind_at(
        tree, path, &query_result);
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
        serialized = jushell_commit_value_json(value);
        if (serialized == NULL && result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "candidate value could not be serialized");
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
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    while ((child_name = jushell_tree_child_name_at(
                tree, path, index)) != NULL) {
        json_object *child;
        if (!jushell_commit_path_append(path_builder, child_name)) {
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            json_object_put(container);
            jushell_path_destroy(path);
            return NULL;
        }
        child = jushell_commit_node_json(tree, path_builder, result);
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
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                jushell_path_destroy(path);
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
jushell_commit_tree_json(
    const jushell_tree *tree,
    jushell_result **result)
{
    jushell_commit_path_builder path_builder = {NULL, 0, 0};
    json_object *configuration =
        jushell_commit_node_json(tree, &path_builder, result);
    free(path_builder.segments);
    return configuration;
}

static char *
jushell_commit_candidate_json(
    const jushell_tree *tree,
    uint64_t base_revision,
    size_t *length,
    jushell_result **result)
{
    json_object *envelope = NULL;
    json_object *configuration = NULL;
    json_object *format_version = NULL;
    json_object *base_revision_json = NULL;
    const char *serialized;
    const char *error_message;
    char *copy = NULL;
    size_t serialized_length;

    if (result != NULL) {
        *result = NULL;
    }
    if (length != NULL) {
        *length = 0;
    }
    envelope = json_object_new_object();
    if (envelope == NULL) {
        error_message = "candidate envelope allocation failed";
        goto internal_error;
    }
    configuration = jushell_commit_tree_json(tree, NULL);
    if (configuration == NULL) {
        error_message = "candidate configuration allocation failed";
        goto internal_error;
    }
    format_version = json_object_new_int(1);
    if (format_version == NULL) {
        error_message = "candidate version allocation failed";
        goto internal_error;
    }
    base_revision_json =
        base_revision == 0
            ? json_object_new_null()
            : json_object_new_uint64(base_revision);
    if (base_revision != 0 && base_revision_json == NULL) {
        error_message = "candidate base revision allocation failed";
        goto internal_error;
    }
    json_object_object_add(envelope, "format_version", format_version);
    format_version = NULL;
    json_object_object_add(envelope, "base_revision", base_revision_json);
    base_revision_json = NULL;
    json_object_object_add(envelope, "configuration", configuration);
    configuration = NULL;

    serialized = json_object_to_json_string_ext(
        envelope, JSON_C_TO_STRING_PLAIN);
    if (serialized == NULL) {
        error_message = "candidate JSON formatting failed";
        goto internal_error;
    }
    serialized_length = strlen(serialized);
    copy = malloc(serialized_length);
    if (copy == NULL) {
        error_message = "candidate document allocation failed";
        goto internal_error;
    }
    memcpy(copy, serialized, serialized_length);
    if (length != NULL) {
        *length = serialized_length;
    }
    json_object_put(envelope);
    return copy;

internal_error:
    json_object_put(format_version);
    json_object_put(base_revision_json);
    json_object_put(configuration);
    json_object_put(envelope);
    free(copy);
    if (result != NULL) {
        *result = jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR,
            error_message);
    }
    return NULL;
}

static bool
jushell_commit_json_has_type(
    json_object *object,
    json_type expected)
{
    return object != NULL && json_object_get_type(object) == expected;
}

static bool
jushell_commit_json_string(
    json_object *object,
    const char **text,
    size_t *length)
{
    if (!jushell_commit_json_has_type(object, json_type_string)) {
        return false;
    }
    *text = json_object_get_string(object);
    *length = (size_t)json_object_get_string_len(object);
    return *text != NULL;
}

static jushell_value *
jushell_commit_value_from_json(
    const jushell_node_desc *schema,
    json_object *object)
{
    switch (schema->leaf_type) {
    case JUSHELL_LEAF_STRING: {
        const char *text;
        size_t length;
        if (!jushell_commit_json_string(object, &text, &length)) {
            return NULL;
        }
        return jushell_value_string(text, length, NULL);
    }
    case JUSHELL_LEAF_ENUM: {
        const char *text;
        size_t length;
        if (!jushell_commit_json_string(object, &text, &length)) {
            return NULL;
        }
        return jushell_value_enum(text, length, NULL);
    }
    case JUSHELL_LEAF_INT64:
        if (!jushell_commit_json_has_type(object, json_type_int)) {
            return NULL;
        }
        return jushell_value_int64(
            json_object_get_int64(object), NULL);
    case JUSHELL_LEAF_UINT64:
        if (!jushell_commit_json_has_type(object, json_type_int)) {
            return NULL;
        }
        return jushell_value_uint64(
            json_object_get_uint64(object), NULL);
    case JUSHELL_LEAF_DOUBLE: {
        double value;
        if (!jushell_commit_json_has_type(object, json_type_double) &&
            !jushell_commit_json_has_type(object, json_type_int)) {
            return NULL;
        }
        value = json_object_get_double(object);
        if (!isfinite(value)) {
            return NULL;
        }
        return jushell_value_double(value, NULL);
    }
    case JUSHELL_LEAF_BOOL:
        if (!jushell_commit_json_has_type(object, json_type_boolean)) {
            return NULL;
        }
        return jushell_value_bool(
            json_object_get_boolean(object), NULL);
    default:
        return NULL;
    }
}

static bool
jushell_commit_parse_int64(
    const char *text,
    size_t length,
    int64_t *value)
{
    char *terminated;
    char *end;
    long long parsed;
    size_t position = 0;

    if (length == 0) {
        return false;
    }
    if (text[position] == '-') {
        ++position;
    }
    if (position == length ||
        (text[position] == '0' && position + 1 != length)) {
        return false;
    }
    for (size_t i = position; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        return false;
    }
    memcpy(terminated, text, length);
    terminated[length] = '\0';
    errno = 0;
    parsed = strtoll(terminated, &end, 10);
    if (errno == ERANGE || end != terminated + length) {
        free(terminated);
        return false;
    }
    free(terminated);
    *value = (int64_t)parsed;
    return true;
}

static bool
jushell_commit_parse_uint64(
    const char *text,
    size_t length,
    uint64_t *value)
{
    char *terminated;
    char *end;
    unsigned long long parsed;

    if (length == 0 || text[0] == '-' || text[0] == '+' ||
        (text[0] == '0' && length != 1)) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        return false;
    }
    memcpy(terminated, text, length);
    terminated[length] = '\0';
    errno = 0;
    parsed = strtoull(terminated, &end, 10);
    if (errno == ERANGE || end != terminated + length) {
        free(terminated);
        return false;
    }
    free(terminated);
    *value = (uint64_t)parsed;
    return true;
}

static bool
jushell_commit_parse_double(
    const char *text,
    size_t length,
    double *value)
{
    size_t position = 0;
    char *terminated;
    char *end;
    double parsed;

    if (length == 0) {
        return false;
    }
    if (text[position] == '-') {
        ++position;
    }
    if (position == length || text[position] < '0' ||
        text[position] > '9') {
        return false;
    }
    if (text[position] == '0' &&
        position + 1 < length &&
        text[position + 1] >= '0' &&
        text[position + 1] <= '9') {
        return false;
    }
    while (position < length &&
           text[position] >= '0' &&
           text[position] <= '9') {
        ++position;
    }
    if (position < length && text[position] == '.') {
        ++position;
        if (position == length || text[position] < '0' ||
            text[position] > '9') {
            return false;
        }
        while (position < length &&
               text[position] >= '0' &&
               text[position] <= '9') {
            ++position;
        }
    }
    if (position < length &&
        (text[position] == 'e' || text[position] == 'E')) {
        ++position;
        if (position < length &&
            (text[position] == '+' || text[position] == '-')) {
            ++position;
        }
        if (position == length || text[position] < '0' ||
            text[position] > '9') {
            return false;
        }
        while (position < length &&
               text[position] >= '0' &&
               text[position] <= '9') {
            ++position;
        }
    }
    if (position != length) {
        return false;
    }

    terminated = malloc(length + 1);
    if (terminated == NULL) {
        return false;
    }
    memcpy(terminated, text, length);
    terminated[length] = '\0';
    errno = 0;
    parsed = strtod(terminated, &end);
    if (errno == ERANGE || end != terminated + length ||
        !isfinite(parsed)) {
        free(terminated);
        return false;
    }
    free(terminated);
    *value = parsed;
    return true;
}

static jushell_value *
jushell_commit_value_from_text(
    jushell_leaf_type type,
    const char *text,
    size_t length)
{
    switch (type) {
    case JUSHELL_LEAF_STRING:
        return jushell_value_string(text, length, NULL);
    case JUSHELL_LEAF_ENUM:
        return jushell_value_enum(text, length, NULL);
    case JUSHELL_LEAF_INT64: {
        int64_t value;
        return jushell_commit_parse_int64(text, length, &value)
                   ? jushell_value_int64(value, NULL)
                   : NULL;
    }
    case JUSHELL_LEAF_UINT64: {
        uint64_t value;
        return jushell_commit_parse_uint64(text, length, &value)
                   ? jushell_value_uint64(value, NULL)
                   : NULL;
    }
    case JUSHELL_LEAF_DOUBLE: {
        double value;
        return jushell_commit_parse_double(text, length, &value)
                   ? jushell_value_double(value, NULL)
                   : NULL;
    }
    case JUSHELL_LEAF_BOOL:
        if (length == 4 && memcmp(text, "true", 4) == 0) {
            return jushell_value_bool(true, NULL);
        }
        if (length == 5 && memcmp(text, "false", 5) == 0) {
            return jushell_value_bool(false, NULL);
        }
        return NULL;
    default:
        return NULL;
    }
}

static bool
jushell_commit_json_to_tree(
    jushell_tree *tree,
    const jushell_node_desc *schema,
    json_object *object,
    jushell_commit_path_builder *path_builder,
    jushell_result **result)
{
    if (schema->kind == JUSHELL_NODE_LEAF) {
        jushell_path *path;
        jushell_value *value =
            jushell_commit_value_from_json(schema, object);
        jushell_result *mutation;

        if (value == NULL) {
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "candidate leaf has the wrong value type");
            }
            return false;
        }
        path = jushell_commit_path_current(path_builder, result);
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
                *result = jushell_commit_error(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "candidate leaf could not be restored");
            }
            return false;
        }
        jushell_result_destroy(mutation);
        return true;
    }

    {
        jushell_path *path =
            jushell_commit_path_current(path_builder, result);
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
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_STATE_CORRUPT,
                        "candidate container could not be restored");
                }
                return false;
            }
            jushell_result_destroy(mutation);
        }
        jushell_path_destroy(path);
    }

    if (schema->kind == JUSHELL_NODE_LIST) {
        size_t item_count;
        if (!jushell_commit_json_has_type(object, json_type_array)) {
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "candidate list is not an array");
            }
            return false;
        }
        item_count = json_object_array_length(object);
        for (size_t i = 0; i < item_count; ++i) {
            json_object *item = json_object_array_get_idx(object, i);
            json_object *identity_object;
            const char *identity;
            size_t identity_length;

            if (!jushell_commit_json_has_type(item, json_type_object) ||
                !json_object_object_get_ex(
                    item,
                    schema->identity_leaf,
                    &identity_object) ||
                !jushell_commit_json_string(
                    identity_object,
                    &identity,
                    &identity_length) ||
                identity_length == 0 ||
                memchr(identity, '\0', identity_length) != NULL) {
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_STATE_CORRUPT,
                        "candidate list item has no valid identity");
                }
                return false;
            }
            if (!jushell_commit_path_append(path_builder, identity)) {
                if (result != NULL) {
                    *result = jushell_commit_error(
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
                        *result = jushell_commit_error(
                            JUSHELL_STATUS_STATE_CORRUPT,
                            "candidate list identity is duplicated");
                    }
                    return false;
                }
            }
            if (!jushell_commit_json_to_tree(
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

    if (!jushell_commit_json_has_type(object, json_type_object)) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "candidate container is not an object");
        }
        return false;
    }

    {
        json_object_object_foreach(object, key, child) {
            const jushell_node_desc *child_schema =
                schema->kind == JUSHELL_NODE_OBJECT
                    ? jushell_commit_schema_child(schema, key)
                    : schema->dynamic_child;

            if (child_schema == NULL ||
                !jushell_commit_path_append(path_builder, key)) {
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_STATE_CORRUPT,
                        "candidate contains an unknown field");
                }
                return false;
            }
            if (!jushell_commit_json_to_tree(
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

static bool
jushell_commit_load_candidate(
    jushell_commit_context *commit,
    jushell_result **result)
{
    jushell_state_document *document;
    const char *bytes;
    size_t length;
    char *terminated;
    json_tokener *tokener;
    json_object *envelope = NULL;
    json_object *configuration = NULL;
    json_object *format_version = NULL;
    json_object *base_revision = NULL;
    enum json_tokener_error parse_error;
    jushell_result *read_result = NULL;
    jushell_result *exists_result = NULL;
    jushell_commit_path_builder path_builder = {NULL, 0, 0};
    jushell_tree *candidate;

    if (!jushell_state_store_document_exists(
            commit->store, "candidate.json", &exists_result)) {
        bool absent =
            jushell_result_status(exists_result) == JUSHELL_STATUS_OK;
        if (!absent && result != NULL) {
            *result = exists_result;
        } else {
            jushell_result_destroy(exists_result);
        }
        if (absent) {
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_OK, "commit context opened");
            }
            return true;
        }
        return false;
    }
    jushell_result_destroy(exists_result);

    document = jushell_state_store_read_document(
        commit->store, "candidate.json", &read_result);
    if (document == NULL) {
        if (result != NULL) {
            *result = read_result;
        } else {
            jushell_result_destroy(read_result);
        }
        return false;
    }
    jushell_result_destroy(read_result);
    bytes = jushell_state_document_bytes(document, &length);
    if (bytes == NULL || length > INT_MAX ||
        memchr(bytes, '\0', length) != NULL) {
        jushell_state_document_destroy(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "candidate document is malformed");
        }
        return false;
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        jushell_state_document_destroy(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    memcpy(terminated, bytes, length);
    terminated[length] = '\0';
    jushell_state_document_destroy(document);

    tokener = json_tokener_new();
    if (tokener == NULL) {
        free(terminated);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    envelope = json_tokener_parse_ex(
        tokener, terminated, (int)length);
    parse_error = json_tokener_get_error(tokener);
    if (parse_error != json_tokener_success ||
        json_tokener_get_parse_end(tokener) != length ||
        !jushell_commit_json_has_type(envelope, json_type_object) ||
        !json_object_object_get_ex(
            envelope, "format_version", &format_version) ||
        !jushell_commit_json_has_type(format_version, json_type_int) ||
        !json_object_object_get_ex(
            envelope, "base_revision", &base_revision) ||
        !json_object_object_get_ex(
            envelope, "configuration", &configuration)) {
        json_tokener_free(tokener);
        json_object_put(envelope);
        free(terminated);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "candidate document is malformed");
        }
        return false;
    }
    json_tokener_free(tokener);
    free(terminated);

    if (json_object_get_int64(format_version) != 1) {
        json_object_put(envelope);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_UNSUPPORTED_STATE_VERSION,
                "candidate state version is unsupported");
        }
        return false;
    }
    if (json_object_get_type(base_revision) == json_type_null) {
        commit->candidate_base_revision = 0;
    } else if (jushell_commit_json_has_type(
                   base_revision, json_type_int)) {
        if (json_object_get_int64(base_revision) < 0) {
            json_object_put(envelope);
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "candidate base revision is malformed");
            }
            return false;
        }
        commit->candidate_base_revision = json_object_get_uint64(base_revision);
    } else {
        json_object_put(envelope);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "candidate base revision is malformed");
        }
        return false;
    }

    candidate = jushell_tree_create(commit->schema, NULL);
    if (candidate == NULL) {
        json_object_put(envelope);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    if (!jushell_commit_json_to_tree(
            candidate,
            commit->schema,
            configuration,
            &path_builder,
            result)) {
        jushell_tree_destroy(candidate);
        json_object_put(envelope);
        free(path_builder.segments);
        return false;
    }
    free(path_builder.segments);
    json_object_put(envelope);
    jushell_tree_destroy(commit->candidate);
    commit->candidate = candidate;
    commit->dirty = true;
    if (result != NULL) {
        *result = jushell_commit_error(
            JUSHELL_STATUS_OK, "commit context opened");
    }
    return true;
}

jushell_commit_context *
jushell_commit_context_open(
    const jushell_commit_config *config,
    jushell_result **result)
{
    jushell_commit_context *commit;
    jushell_result *tree_result = NULL;

    if (result != NULL) {
        *result = NULL;
    }
    if (!jushell_commit_config_valid(config)) {
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INVALID_VALUE,
                "commit configuration is invalid");
        }
        return NULL;
    }

    commit = calloc(1, sizeof(*commit));
    if (commit == NULL) {
        if (result != NULL) {
            *result = jushell_result_create(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    commit->retention_limit =
        config->retention_limit == 0 ? 50 : config->retention_limit;
    commit->schema = config->schema;

    commit->candidate = jushell_tree_create(config->schema, &tree_result);
    if (commit->candidate == NULL) {
        if (result != NULL) {
            *result = tree_result;
        } else {
            jushell_result_destroy(tree_result);
        }
        free(commit);
        return NULL;
    }
    jushell_result_destroy(tree_result);
    tree_result = NULL;

    commit->committed = jushell_tree_create(config->schema, &tree_result);
    if (commit->committed == NULL) {
        if (result != NULL) {
            *result = tree_result;
        } else {
            jushell_result_destroy(tree_result);
        }
        jushell_tree_destroy(commit->candidate);
        free(commit);
        return NULL;
    }
    jushell_result_destroy(tree_result);

    commit->store =
        jushell_state_store_open(config->state_directory, result);
    if (commit->store == NULL) {
        jushell_tree_destroy(commit->candidate);
        jushell_tree_destroy(commit->committed);
        free(commit);
        return NULL;
    }
    if (!jushell_commit_load_candidate(commit, result)) {
        jushell_commit_context_close(commit);
        return NULL;
    }
    return commit;
}

const jushell_tree *
jushell_commit_context_candidate(
    const jushell_commit_context *commit)
{
    return commit == NULL ? NULL : commit->candidate;
}

const jushell_tree *
jushell_commit_context_committed(
    const jushell_commit_context *commit)
{
    return commit == NULL ? NULL : commit->committed;
}

bool
jushell_commit_context_is_dirty(const jushell_commit_context *commit)
{
    return commit != NULL && commit->dirty;
}

uint64_t
jushell_commit_context_candidate_base_revision(
    const jushell_commit_context *commit)
{
    return commit == NULL ? 0 : commit->candidate_base_revision;
}

uint64_t
jushell_commit_context_current_revision(
    const jushell_commit_context *commit)
{
    return commit == NULL ? 0 : commit->current_revision;
}

static jushell_result *
jushell_commit_accept_mutation(
    jushell_commit_context *commit,
    jushell_tree *working,
    jushell_result *mutation)
{
    jushell_result *serialization_result = NULL;
    jushell_result *write_result;
    char *document;
    size_t length;

    if (jushell_result_status(mutation) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(working);
        return mutation;
    }
    document = jushell_commit_candidate_json(
        working,
        commit->candidate_base_revision,
        &length,
        &serialization_result);
    if (document == NULL) {
        jushell_tree_destroy(working);
        jushell_result_destroy(mutation);
        return serialization_result;
    }
    write_result = jushell_state_store_write_document(
        commit->store, "candidate.json", document, length);
    free(document);
    if (jushell_result_status(write_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(working);
        jushell_result_destroy(mutation);
        return write_result;
    }
    jushell_result_destroy(write_result);
    jushell_tree_destroy(commit->candidate);
    commit->candidate = working;
    commit->dirty = true;
    return mutation;
}

jushell_result *
jushell_commit_context_set(
    jushell_commit_context *commit,
    const jushell_path *path,
    const jushell_value *value)
{
    jushell_tree *working;
    jushell_result *mutation;

    if (commit == NULL || path == NULL || value == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context, path, and value are required");
    }
    working = jushell_tree_copy(commit->candidate, NULL);
    if (working == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    mutation = jushell_tree_set(working, path, value);
    return jushell_commit_accept_mutation(
        commit, working, mutation);
}

jushell_result *
jushell_commit_context_set_text(
    jushell_commit_context *commit,
    const jushell_path *path,
    const char *value,
    size_t length)
{
    jushell_result *type_result = NULL;
    jushell_leaf_type type;
    jushell_value *typed;
    jushell_result *result;

    if (commit == NULL || path == NULL ||
        (value == NULL && length != 0)) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context, path, and value are required");
    }
    type = jushell_tree_leaf_type_at(
        commit->candidate, path, &type_result);
    if (type == 0) {
        jushell_result_destroy(type_result);
        result = jushell_commit_error(
            JUSHELL_STATUS_INVALID_PATH,
            "set path does not name a schema leaf");
        (void)jushell_result_set_path(result, jushell_path_text(path));
        return result;
    }
    jushell_result_destroy(type_result);
    typed = jushell_commit_value_from_text(
        type, value == NULL ? "" : value, length);
    if (typed == NULL) {
        result = jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "value is not valid for the leaf type");
        (void)jushell_result_set_path(result, jushell_path_text(path));
        return result;
    }
    result = jushell_commit_context_set(commit, path, typed);
    jushell_value_destroy(typed);
    return result;
}

jushell_result *
jushell_commit_context_edit(
    jushell_commit_context *commit,
    const jushell_path *path)
{
    jushell_tree *working;
    jushell_result *mutation;

    if (commit == NULL || path == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context and path are required");
    }
    working = jushell_tree_copy(commit->candidate, NULL);
    if (working == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    mutation = jushell_tree_edit(working, path);
    return jushell_commit_accept_mutation(
        commit, working, mutation);
}

jushell_result *
jushell_commit_context_delete(
    jushell_commit_context *commit,
    const jushell_path *path)
{
    jushell_tree *working;
    jushell_result *mutation;

    if (commit == NULL || path == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context and path are required");
    }
    working = jushell_tree_copy(commit->candidate, NULL);
    if (working == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    mutation = jushell_tree_delete(working, path);
    return jushell_commit_accept_mutation(
        commit, working, mutation);
}

void
jushell_commit_context_close(jushell_commit_context *commit)
{
    if (commit == NULL) {
        return;
    }
    jushell_state_store_close(commit->store);
    jushell_tree_destroy(commit->candidate);
    jushell_tree_destroy(commit->committed);
    free(commit);
}
#endif

#endif
