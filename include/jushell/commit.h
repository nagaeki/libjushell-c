#ifndef JUSHELL_COMMIT_H
#define JUSHELL_COMMIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <jushell/state.h>
#include <jushell/tree.h>

typedef struct jushell_commit_context jushell_commit_context;
typedef struct jushell_commit_config jushell_commit_config;
typedef struct jushell_history_entry jushell_history_entry;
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
 * Revision History is newest first and includes the current Revision.
 * Returned entries remain valid until the next mutation, recovery, or close.
 */
JUSHELL_PUBLIC size_t
jushell_commit_context_history_count(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC const jushell_history_entry *
jushell_commit_context_history_entry(
    const jushell_commit_context *commit,
    size_t index);

JUSHELL_PUBLIC uint64_t
jushell_history_entry_revision_id(
    const jushell_history_entry *entry);

JUSHELL_PUBLIC uint64_t
jushell_history_entry_parent_id(
    const jushell_history_entry *entry);

JUSHELL_PUBLIC const char *
jushell_history_entry_committed_at(
    const jushell_history_entry *entry);

JUSHELL_PUBLIC const char *
jushell_history_entry_checksum(
    const jushell_history_entry *entry);

JUSHELL_PUBLIC const char *
jushell_history_entry_metadata(
    const jushell_history_entry *entry,
    size_t *length);

JUSHELL_PUBLIC bool
jushell_history_entry_is_current(
    const jushell_history_entry *entry);

/*
 * A successful commit validates and applies a dirty Candidate, then durably
 * publishes a new Revision and Committed Configuration. A clean Candidate
 * returns JUSHELL_STATUS_NO_CHANGES without invoking apply.
 */
JUSHELL_PUBLIC jushell_result *
jushell_commit_context_commit(jushell_commit_context *commit);

/*
 * Relative rollback uses Revision History indexes where zero selects the
 * current Revision. Absolute rollback selects a retained Revision by ID.
 * Both replace and persist the Candidate as dirty.
 */
JUSHELL_PUBLIC jushell_result *
jushell_commit_context_rollback(
    jushell_commit_context *commit,
    size_t relative);

JUSHELL_PUBLIC jushell_result *
jushell_commit_context_rollback_to(
    jushell_commit_context *commit,
    uint64_t revision_id);

/*
 * Discard replaces the Candidate with Committed Configuration, persists it,
 * and marks it clean.
 */
JUSHELL_PUBLIC jushell_result *
jushell_commit_context_discard(jushell_commit_context *commit);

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
#include <time.h>

struct jushell_commit_context {
    jushell_state_store *store;
    jushell_tree *candidate;
    jushell_tree *committed;
    const jushell_node_desc *schema;
    size_t retention_limit;
    uint64_t current_revision;
    uint64_t candidate_base_revision;
    jushell_candidate_validator_fn candidate_validator;
    void *candidate_validator_context;
    jushell_apply_fn apply;
    void *apply_context;
    jushell_finalize_fn finalize;
    void *finalize_context;
    char *host_metadata;
    size_t host_metadata_length;
    bool dirty;
    jushell_history_entry *history;
    size_t history_count;
};

struct jushell_history_entry {
    uint64_t revision_id;
    uint64_t parent_id;
    char *committed_at;
    char *checksum;
    char *metadata;
    size_t metadata_length;
    bool current;
};

static jushell_result *
jushell_commit_error(jushell_status status, const char *message)
{
    return jushell_result_create(status, message);
}

static bool
jushell_commit_json_has_type(
    json_object *object,
    json_type expected);

static bool
jushell_commit_config_valid(const jushell_commit_config *config)
{
    return config != NULL &&
           config->abi_version == JUSHELL_ABI_VERSION &&
           config->struct_size >= sizeof(*config) &&
           config->state_directory != NULL &&
           config->state_directory[0] != '\0' &&
           config->schema != NULL &&
           (config->host_metadata != NULL ||
            config->host_metadata_length == 0);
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

typedef struct jushell_commit_sha256 {
    uint32_t state[8];
    uint64_t bit_count;
    unsigned char block[64];
    size_t block_length;
} jushell_commit_sha256;

static uint32_t
jushell_commit_rotate_right(uint32_t value, unsigned int count)
{
    return (value >> count) | (value << (32u - count));
}

static void
jushell_commit_sha256_transform(
    jushell_commit_sha256 *context,
    const unsigned char block[64])
{
    static const uint32_t constants[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    uint32_t words[64];
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
    uint32_t e;
    uint32_t f;
    uint32_t g;
    uint32_t h;

    for (size_t i = 0; i < 16; ++i) {
        words[i] =
            ((uint32_t)block[i * 4] << 24) |
            ((uint32_t)block[i * 4 + 1] << 16) |
            ((uint32_t)block[i * 4 + 2] << 8) |
            (uint32_t)block[i * 4 + 3];
    }
    for (size_t i = 16; i < 64; ++i) {
        uint32_t first =
            jushell_commit_rotate_right(words[i - 15], 7) ^
            jushell_commit_rotate_right(words[i - 15], 18) ^
            (words[i - 15] >> 3);
        uint32_t second =
            jushell_commit_rotate_right(words[i - 2], 17) ^
            jushell_commit_rotate_right(words[i - 2], 19) ^
            (words[i - 2] >> 10);
        words[i] = words[i - 16] + first + words[i - 7] + second;
    }

    a = context->state[0];
    b = context->state[1];
    c = context->state[2];
    d = context->state[3];
    e = context->state[4];
    f = context->state[5];
    g = context->state[6];
    h = context->state[7];
    for (size_t i = 0; i < 64; ++i) {
        uint32_t choice = (e & f) ^ (~e & g);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t first =
            jushell_commit_rotate_right(e, 6) ^
            jushell_commit_rotate_right(e, 11) ^
            jushell_commit_rotate_right(e, 25);
        uint32_t second =
            jushell_commit_rotate_right(a, 2) ^
            jushell_commit_rotate_right(a, 13) ^
            jushell_commit_rotate_right(a, 22);
        uint32_t first_sum = h + first + choice + constants[i] + words[i];
        uint32_t second_sum = second + majority;

        h = g;
        g = f;
        f = e;
        e = d + first_sum;
        d = c;
        c = b;
        b = a;
        a = first_sum + second_sum;
    }
    context->state[0] += a;
    context->state[1] += b;
    context->state[2] += c;
    context->state[3] += d;
    context->state[4] += e;
    context->state[5] += f;
    context->state[6] += g;
    context->state[7] += h;
}

static void
jushell_commit_sha256_init(jushell_commit_sha256 *context)
{
    static const uint32_t initial_state[8] = {
        0x6a09e667u,
        0xbb67ae85u,
        0x3c6ef372u,
        0xa54ff53au,
        0x510e527fu,
        0x9b05688cu,
        0x1f83d9abu,
        0x5be0cd19u,
    };

    memcpy(context->state, initial_state, sizeof(initial_state));
    context->bit_count = 0;
    context->block_length = 0;
}

static void
jushell_commit_sha256_update(
    jushell_commit_sha256 *context,
    const unsigned char *bytes,
    size_t length)
{
    while (length != 0) {
        size_t available = sizeof(context->block) - context->block_length;
        size_t amount = length < available ? length : available;

        memcpy(context->block + context->block_length, bytes, amount);
        context->block_length += amount;
        context->bit_count += (uint64_t)amount * 8u;
        bytes += amount;
        length -= amount;
        if (context->block_length == sizeof(context->block)) {
            jushell_commit_sha256_transform(context, context->block);
            context->block_length = 0;
        }
    }
}

static void
jushell_commit_sha256_final(
    jushell_commit_sha256 *context,
    unsigned char digest[32])
{
    static const unsigned char final_byte = 0x80u;
    unsigned char zero = 0;
    unsigned char length_bytes[8];
    uint64_t bit_count = context->bit_count;

    jushell_commit_sha256_update(context, &final_byte, 1);
    while (context->block_length != 56) {
        jushell_commit_sha256_update(context, &zero, 1);
    }
    for (size_t i = 0; i < sizeof(length_bytes); ++i) {
        length_bytes[7 - i] = (unsigned char)(bit_count & 0xffu);
        bit_count >>= 8;
    }
    jushell_commit_sha256_update(
        context, length_bytes, sizeof(length_bytes));
    for (size_t i = 0; i < 8; ++i) {
        digest[i * 4] = (unsigned char)(context->state[i] >> 24);
        digest[i * 4 + 1] = (unsigned char)(context->state[i] >> 16);
        digest[i * 4 + 2] = (unsigned char)(context->state[i] >> 8);
        digest[i * 4 + 3] = (unsigned char)context->state[i];
    }
}

static bool
jushell_commit_checksum(
    json_object *configuration,
    char checksum[65])
{
    static const char hexadecimal[] = "0123456789abcdef";
    const char *serialized = json_object_to_json_string_ext(
        configuration, JSON_C_TO_STRING_PLAIN);
    unsigned char digest[32];
    jushell_commit_sha256 context;

    if (serialized == NULL) {
        return false;
    }
    jushell_commit_sha256_init(&context);
    jushell_commit_sha256_update(
        &context,
        (const unsigned char *)serialized,
        strlen(serialized));
    jushell_commit_sha256_final(&context, digest);
    for (size_t i = 0; i < sizeof(digest); ++i) {
        checksum[i * 2] = hexadecimal[digest[i] >> 4];
        checksum[i * 2 + 1] = hexadecimal[digest[i] & 0x0fu];
    }
    checksum[64] = '\0';
    return true;
}

static char *
jushell_commit_document_copy(
    json_object *document,
    size_t *length,
    jushell_result **result)
{
    const char *serialized;
    char *copy;
    size_t serialized_length;

    serialized = json_object_to_json_string_ext(
        document, JSON_C_TO_STRING_PLAIN);
    if (serialized == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "state document formatting failed");
        }
        return NULL;
    }
    serialized_length = strlen(serialized);
    copy = malloc(serialized_length);
    if (copy == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    memcpy(copy, serialized, serialized_length);
    if (length != NULL) {
        *length = serialized_length;
    }
    return copy;
}

static bool
jushell_commit_timestamp(char timestamp[21])
{
    time_t now = time(NULL);
    struct tm utc;
    static const char format[] = "%Y-%m-%dT%H:%M:%SZ";
    size_t length;

    if (now == (time_t)-1 || gmtime_r(&now, &utc) == NULL) {
        return false;
    }
    length = strftime(timestamp, 21, format, &utc);
    return length == 20;
}

static json_object *
jushell_commit_metadata_json(
    const jushell_commit_context *commit,
    jushell_result **result)
{
    json_object *metadata;
    json_object *parsed_metadata;
    json_tokener *tokener;
    enum json_tokener_error parse_error;
    char *terminated;

    metadata = json_object_new_object();
    if (metadata == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    if (commit->host_metadata_length == 0) {
        return metadata;
    }
    if (commit->host_metadata_length > INT_MAX) {
        json_object_put(metadata);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "host metadata is too large");
        }
        return NULL;
    }
    terminated = malloc(commit->host_metadata_length + 1);
    if (terminated == NULL) {
        json_object_put(metadata);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    memcpy(
        terminated,
        commit->host_metadata,
        commit->host_metadata_length);
    terminated[commit->host_metadata_length] = '\0';
    tokener = json_tokener_new();
    if (tokener == NULL) {
        free(terminated);
        json_object_put(metadata);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    parsed_metadata = json_tokener_parse_ex(
        tokener,
        terminated,
        (int)commit->host_metadata_length);
    parse_error = json_tokener_get_error(tokener);
    if (parse_error != json_tokener_success ||
        json_tokener_get_parse_end(tokener) !=
            commit->host_metadata_length ||
        !jushell_commit_json_has_type(parsed_metadata, json_type_object)) {
        json_tokener_free(tokener);
        json_object_put(parsed_metadata);
        json_object_put(metadata);
        free(terminated);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "host metadata is not a JSON object");
        }
        return NULL;
    }
    json_tokener_free(tokener);
    free(terminated);
    json_object_put(metadata);
    return parsed_metadata;
}

static json_object *
jushell_commit_revision_json(
    uint64_t revision_id,
    uint64_t parent_id,
    const char *committed_at,
    const char checksum[65],
    json_object *metadata)
{
    json_object *revision = json_object_new_object();
    json_object *id = json_object_new_uint64(revision_id);
    json_object *parent = parent_id == 0
                              ? json_object_new_null()
                              : json_object_new_uint64(parent_id);
    json_object *committed = json_object_new_string(committed_at);
    json_object *checksum_json = json_object_new_string(checksum);

    if (revision == NULL || id == NULL || committed == NULL ||
        checksum_json == NULL ||
        (parent_id != 0 && parent == NULL)) {
        json_object_put(id);
        json_object_put(parent);
        json_object_put(committed);
        json_object_put(checksum_json);
        json_object_put(revision);
        return NULL;
    }
    json_object_object_add(revision, "id", id);
    json_object_object_add(revision, "parent_id", parent);
    json_object_object_add(revision, "committed_at", committed);
    json_object_object_add(revision, "checksum", checksum_json);
    json_object_object_add(revision, "metadata", json_object_get(metadata));
    return revision;
}

static char *
jushell_commit_publication_json(
    json_object *configuration,
    uint64_t revision_id,
    uint64_t parent_id,
    const char *committed_at,
    const char checksum[65],
    json_object *metadata,
    size_t *length,
    jushell_result **result)
{
    json_object *document = json_object_new_object();
    json_object *format_version = json_object_new_int(1);
    json_object *revision = jushell_commit_revision_json(
        revision_id,
        parent_id,
        committed_at,
        checksum,
        metadata);
    char *copy;

    if (document == NULL || format_version == NULL || revision == NULL) {
        json_object_put(format_version);
        json_object_put(revision);
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    json_object_object_add(document, "format_version", format_version);
    json_object_object_add(document, "revision", revision);
    json_object_object_add(
        document, "configuration", json_object_get(configuration));
    copy = jushell_commit_document_copy(document, length, result);
    json_object_put(document);
    return copy;
}

static char *
jushell_commit_pending_json(
    json_object *configuration,
    const char *phase,
    uint64_t revision_id,
    uint64_t parent_id,
    const char *committed_at,
    const char checksum[65],
    json_object *metadata,
    size_t *length,
    jushell_result **result)
{
    json_object *document = json_object_new_object();
    json_object *format_version = json_object_new_int(1);
    json_object *phase_json = json_object_new_string(phase);
    json_object *prior = parent_id == 0
                             ? json_object_new_null()
                             : json_object_new_uint64(parent_id);
    json_object *proposed = jushell_commit_revision_json(
        revision_id,
        parent_id,
        committed_at,
        checksum,
        metadata);
    char *copy;

    if (document == NULL || format_version == NULL || phase_json == NULL ||
        (parent_id != 0 && prior == NULL) || proposed == NULL) {
        json_object_put(format_version);
        json_object_put(phase_json);
        json_object_put(prior);
        json_object_put(proposed);
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    json_object_object_add(document, "format_version", format_version);
    json_object_object_add(document, "phase", phase_json);
    json_object_object_add(document, "prior_revision", prior);
    json_object_object_add(document, "proposed_revision", proposed);
    json_object_object_add(
        document, "configuration", json_object_get(configuration));
    copy = jushell_commit_document_copy(document, length, result);
    json_object_put(document);
    return copy;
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

static json_object *
jushell_commit_parse_json_document(
    jushell_state_document *document,
    jushell_result **result)
{
    const char *bytes;
    size_t length;
    char *terminated;
    json_tokener *tokener;
    json_object *parsed;
    enum json_tokener_error parse_error;

    bytes = jushell_state_document_bytes(document, &length);
    if (bytes == NULL || length > INT_MAX ||
        memchr(bytes, '\0', length) != NULL) {
        jushell_state_document_destroy(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "state document is malformed");
        }
        return NULL;
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        jushell_state_document_destroy(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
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
        return NULL;
    }
    parsed = json_tokener_parse_ex(tokener, terminated, (int)length);
    parse_error = json_tokener_get_error(tokener);
    if (parse_error != json_tokener_success ||
        json_tokener_get_parse_end(tokener) != length ||
        !jushell_commit_json_has_type(parsed, json_type_object)) {
        json_tokener_free(tokener);
        json_object_put(parsed);
        free(terminated);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "state document is malformed");
        }
        return NULL;
    }
    json_tokener_free(tokener);
    free(terminated);
    return parsed;
}

static json_object *
jushell_commit_read_json_document(
    jushell_commit_context *commit,
    const char *name,
    jushell_result **result)
{
    jushell_result *read_result = NULL;
    jushell_state_document *document = jushell_state_store_read_document(
        commit->store, name, &read_result);

    if (document == NULL) {
        if (result != NULL) {
            *result = read_result;
        } else {
            jushell_result_destroy(read_result);
        }
        return NULL;
    }
    jushell_result_destroy(read_result);
    return jushell_commit_parse_json_document(document, result);
}

static bool
jushell_commit_trees_equal(
    const jushell_tree *left,
    const jushell_tree *right)
{
    jushell_result *left_result = NULL;
    jushell_result *right_result = NULL;
    json_object *left_json = jushell_commit_tree_json(left, &left_result);
    json_object *right_json = jushell_commit_tree_json(right, &right_result);
    const char *left_text;
    const char *right_text;
    bool equal;

    if (left_json == NULL || right_json == NULL) {
        jushell_result_destroy(left_result);
        jushell_result_destroy(right_result);
        json_object_put(left_json);
        json_object_put(right_json);
        return false;
    }
    jushell_result_destroy(left_result);
    jushell_result_destroy(right_result);
    left_text =
        json_object_to_json_string_ext(left_json, JSON_C_TO_STRING_PLAIN);
    right_text =
        json_object_to_json_string_ext(right_json, JSON_C_TO_STRING_PLAIN);
    equal = left_text != NULL && right_text != NULL &&
            strcmp(left_text, right_text) == 0;
    json_object_put(left_json);
    json_object_put(right_json);
    return equal;
}

static bool
jushell_commit_checksum_is_valid(const char *checksum, size_t length)
{
    if (checksum == NULL || length != 64) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if (!((checksum[i] >= '0' && checksum[i] <= '9') ||
              (checksum[i] >= 'a' && checksum[i] <= 'f'))) {
            return false;
        }
    }
    return true;
}

static char *
jushell_commit_copy_text(const char *text, size_t length)
{
    char *copy = malloc(length + 1);

    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

static void
jushell_commit_history_clear(jushell_commit_context *commit)
{
    for (size_t i = 0; i < commit->history_count; ++i) {
        free(commit->history[i].committed_at);
        free(commit->history[i].checksum);
        free(commit->history[i].metadata);
    }
    free(commit->history);
    commit->history = NULL;
    commit->history_count = 0;
}

static bool
jushell_commit_history_append(
    jushell_commit_context *commit,
    json_object *document,
    bool current,
    jushell_result **result)
{
    json_object *format_version = NULL;
    json_object *revision = NULL;
    json_object *id = NULL;
    json_object *parent = NULL;
    json_object *committed_at = NULL;
    json_object *checksum = NULL;
    json_object *metadata = NULL;
    const char *committed_at_text;
    const char *checksum_text;
    const char *metadata_text;
    size_t committed_at_length = 0;
    size_t checksum_length = 0;
    uint64_t revision_id;
    uint64_t parent_id = 0;
    jushell_history_entry *entries;
    jushell_history_entry *entry;

    if (!json_object_object_get_ex(
            document, "format_version", &format_version) ||
        !jushell_commit_json_has_type(format_version, json_type_int) ||
        json_object_get_int64(format_version) != 1 ||
        !json_object_object_get_ex(document, "revision", &revision) ||
        !jushell_commit_json_has_type(revision, json_type_object) ||
        !json_object_object_get_ex(revision, "id", &id) ||
        !jushell_commit_json_has_type(id, json_type_int) ||
        json_object_get_int64(id) <= 0 ||
        !json_object_object_get_ex(revision, "parent_id", &parent) ||
        !json_object_object_get_ex(
            revision, "committed_at", &committed_at) ||
        !jushell_commit_json_string(
            committed_at, &committed_at_text, &committed_at_length) ||
        committed_at_length == 0 ||
        !json_object_object_get_ex(
            revision, "checksum", &checksum) ||
        !jushell_commit_json_string(
            checksum, &checksum_text, &checksum_length) ||
        !jushell_commit_checksum_is_valid(checksum_text, checksum_length) ||
        !json_object_object_get_ex(revision, "metadata", &metadata) ||
        !jushell_commit_json_has_type(metadata, json_type_object)) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision history document is malformed");
        }
        return false;
    }
    if (json_object_get_type(parent) != json_type_null) {
        if (!jushell_commit_json_has_type(parent, json_type_int) ||
            json_object_get_int64(parent) <= 0) {
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "revision history parent is malformed");
            }
            return false;
        }
        parent_id = json_object_get_uint64(parent);
    }
    revision_id = json_object_get_uint64(id);
    if (parent_id >= revision_id) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision history parent is invalid");
        }
        return false;
    }
    metadata_text =
        json_object_to_json_string_ext(metadata, JSON_C_TO_STRING_PLAIN);
    if (metadata_text == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision metadata is malformed");
        }
        return false;
    }
    entries = realloc(
        commit->history,
        (commit->history_count + 1) * sizeof(*commit->history));
    if (entries == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    commit->history = entries;
    entry = &commit->history[commit->history_count];
    memset(entry, 0, sizeof(*entry));
    entry->revision_id = revision_id;
    entry->parent_id = parent_id;
    entry->current = current;
    entry->committed_at = jushell_commit_copy_text(
        committed_at_text, committed_at_length);
    entry->checksum = jushell_commit_copy_text(
        checksum_text, checksum_length);
    entry->metadata_length = strlen(metadata_text);
    entry->metadata = jushell_commit_copy_text(
        metadata_text, entry->metadata_length);
    if (entry->committed_at == NULL || entry->checksum == NULL ||
        entry->metadata == NULL) {
        free(entry->committed_at);
        free(entry->checksum);
        free(entry->metadata);
        memset(entry, 0, sizeof(*entry));
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    ++commit->history_count;
    return true;
}

static bool
jushell_commit_load_history(
    jushell_commit_context *commit,
    jushell_result **result)
{
    uint64_t revision_id;

    jushell_commit_history_clear(commit);
    if (commit->current_revision == 0) {
        return true;
    }
    for (revision_id = commit->current_revision;
         revision_id > 0;
         --revision_id) {
        json_object *document;

        if (revision_id == commit->current_revision) {
            document = jushell_commit_read_json_document(
                commit, "current.json", result);
        } else {
            jushell_result *read_result = NULL;
            jushell_state_document *state_document =
                jushell_state_store_read_revision(
                    commit->store, revision_id, &read_result);

            if (state_document == NULL) {
                if (jushell_result_status(read_result) ==
                    JUSHELL_STATUS_REVISION_NOT_FOUND) {
                    jushell_result_destroy(read_result);
                    break;
                }
                if (result != NULL) {
                    *result = read_result;
                } else {
                    jushell_result_destroy(read_result);
                }
                jushell_commit_history_clear(commit);
                return false;
            }
            jushell_result_destroy(read_result);
            document = jushell_commit_parse_json_document(
                state_document, result);
        }
        if (document == NULL ||
            !jushell_commit_history_append(
                commit,
                document,
                revision_id == commit->current_revision,
                result)) {
            json_object_put(document);
            jushell_commit_history_clear(commit);
            return false;
        }
        json_object_put(document);
    }
    return true;
}

static jushell_result *
jushell_commit_prune_history(jushell_commit_context *commit)
{
    size_t keep_prior_entries =
        commit->retention_limit > 0 ? commit->retention_limit - 1 : 0;

    for (size_t i = keep_prior_entries;
         i < commit->history_count;
         ++i) {
        jushell_result *result = jushell_state_store_remove_revision(
            commit->store, commit->history[i].revision_id);

        if (jushell_result_status(result) != JUSHELL_STATUS_OK) {
            return result;
        }
        jushell_result_destroy(result);
    }
    return NULL;
}

static jushell_tree *
jushell_commit_load_revision_tree(
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result **result)
{
    jushell_state_document *state_document;
    json_object *document;
    json_object *format_version = NULL;
    json_object *revision = NULL;
    json_object *id = NULL;
    json_object *checksum = NULL;
    json_object *configuration = NULL;
    const char *checksum_text;
    size_t checksum_length = 0;
    char calculated_checksum[65];
    jushell_commit_path_builder path_builder = {NULL, 0, 0};
    jushell_tree *tree;
    jushell_result *read_result = NULL;

    if (revision_id == commit->current_revision) {
        return jushell_tree_copy(commit->committed, result);
    }
    state_document = jushell_state_store_read_revision(
        commit->store, revision_id, &read_result);
    if (state_document == NULL) {
        if (result != NULL) {
            *result = read_result;
        } else {
            jushell_result_destroy(read_result);
        }
        return NULL;
    }
    jushell_result_destroy(read_result);
    document = jushell_commit_parse_json_document(
        state_document, result);
    if (document == NULL) {
        return NULL;
    }
    if (!json_object_object_get_ex(
            document, "format_version", &format_version) ||
        !jushell_commit_json_has_type(format_version, json_type_int) ||
        json_object_get_int64(format_version) != 1 ||
        !json_object_object_get_ex(document, "revision", &revision) ||
        !jushell_commit_json_has_type(revision, json_type_object) ||
        !json_object_object_get_ex(revision, "id", &id) ||
        !jushell_commit_json_has_type(id, json_type_int) ||
        json_object_get_uint64(id) != revision_id ||
        !json_object_object_get_ex(
            revision, "checksum", &checksum) ||
        !jushell_commit_json_string(
            checksum, &checksum_text, &checksum_length) ||
        !jushell_commit_checksum_is_valid(
            checksum_text, checksum_length) ||
        !json_object_object_get_ex(
            document, "configuration", &configuration) ||
        !jushell_commit_json_has_type(configuration, json_type_object) ||
        !jushell_commit_checksum(
            configuration, calculated_checksum) ||
        memcmp(checksum_text, calculated_checksum, 64) != 0) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "rollback revision document is malformed");
        }
        return NULL;
    }
    tree = jushell_tree_create(commit->schema, result);
    if (tree == NULL) {
        json_object_put(document);
        return NULL;
    }
    if (!jushell_commit_json_to_tree(
            tree,
            commit->schema,
            configuration,
            &path_builder,
            result)) {
        free(path_builder.segments);
        jushell_tree_destroy(tree);
        json_object_put(document);
        return NULL;
    }
    free(path_builder.segments);
    json_object_put(document);
    return tree;
}

static jushell_result *
jushell_commit_accept_rollback(
    jushell_commit_context *commit,
    jushell_tree *working,
    uint64_t base_revision)
{
    jushell_result *serialization_result = NULL;
    jushell_result *write_result;
    char *document;
    size_t length;

    document = jushell_commit_candidate_json(
        working,
        base_revision,
        &length,
        &serialization_result);
    if (document == NULL) {
        jushell_tree_destroy(working);
        return serialization_result;
    }
    write_result = jushell_state_store_write_document(
        commit->store, "candidate.json", document, length);
    free(document);
    if (jushell_result_status(write_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(working);
        return write_result;
    }
    jushell_result_destroy(write_result);
    jushell_tree_destroy(commit->candidate);
    commit->candidate = working;
    commit->candidate_base_revision = base_revision;
    commit->dirty = true;
    return jushell_commit_error(
        JUSHELL_STATUS_OK, "revision loaded into candidate");
}

static bool
jushell_commit_load_current(
    jushell_commit_context *commit,
    jushell_result **result)
{
    json_object *document = NULL;
    json_object *format_version = NULL;
    json_object *revision = NULL;
    json_object *id = NULL;
    json_object *parent = NULL;
    json_object *committed_at = NULL;
    json_object *checksum = NULL;
    json_object *metadata = NULL;
    json_object *configuration = NULL;
    jushell_result *exists_result = NULL;
    jushell_result *query_result = NULL;
    jushell_commit_path_builder path_builder = {NULL, 0, 0};
    jushell_tree *committed = NULL;
    const char *checksum_text;
    const char *committed_text;
    size_t checksum_length = 0;
    size_t committed_length = 0;
    char calculated_checksum[65];
    uint64_t revision_id;
    uint64_t parent_id = 0;

    if (!jushell_state_store_document_exists(
            commit->store, "current.json", &exists_result)) {
        bool absent =
            jushell_result_status(exists_result) == JUSHELL_STATUS_OK;
        if (!absent && result != NULL) {
            *result = exists_result;
        } else {
            jushell_result_destroy(exists_result);
        }
        return absent;
    }
    jushell_result_destroy(exists_result);
    document = jushell_commit_read_json_document(
        commit, "current.json", result);
    if (document == NULL) {
        return false;
    }
    if (!json_object_object_get_ex(
            document, "format_version", &format_version) ||
        !jushell_commit_json_has_type(format_version, json_type_int) ||
        !json_object_object_get_ex(document, "revision", &revision) ||
        !jushell_commit_json_has_type(revision, json_type_object) ||
        !json_object_object_get_ex(revision, "id", &id) ||
        !jushell_commit_json_has_type(id, json_type_int) ||
        !json_object_object_get_ex(revision, "parent_id", &parent) ||
        !json_object_object_get_ex(
            revision, "committed_at", &committed_at) ||
        !jushell_commit_json_string(
            committed_at, &committed_text, &committed_length) ||
        !json_object_object_get_ex(
            revision, "checksum", &checksum) ||
        !jushell_commit_json_string(
            checksum, &checksum_text, &checksum_length) ||
        !json_object_object_get_ex(revision, "metadata", &metadata) ||
        !jushell_commit_json_has_type(metadata, json_type_object) ||
        !json_object_object_get_ex(
            document, "configuration", &configuration) ||
        !jushell_commit_json_has_type(configuration, json_type_object)) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "current revision document is malformed");
        }
        return false;
    }
    if (json_object_get_int64(format_version) != 1) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_UNSUPPORTED_STATE_VERSION,
                "current state version is unsupported");
        }
        return false;
    }
    if (json_object_get_int64(id) <= 0 ||
        committed_length == 0) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "current revision metadata is malformed");
        }
        return false;
    }
    revision_id = json_object_get_uint64(id);
    if (json_object_get_type(parent) == json_type_null) {
        parent_id = 0;
    } else if (jushell_commit_json_has_type(parent, json_type_int) &&
               json_object_get_int64(parent) > 0) {
        parent_id = json_object_get_uint64(parent);
    }
    if ((json_object_get_type(parent) != json_type_null &&
         parent_id == 0) ||
        parent_id >= revision_id ||
        !jushell_commit_checksum_is_valid(
            checksum_text, checksum_length) ||
        !jushell_commit_checksum(configuration, calculated_checksum) ||
        memcmp(checksum_text, calculated_checksum, 64) != 0) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "current revision checksum or parent is invalid");
        }
        return false;
    }
    committed = jushell_tree_create(commit->schema, &query_result);
    if (committed == NULL) {
        json_object_put(document);
        if (result != NULL) {
            *result = query_result;
        } else {
            jushell_result_destroy(query_result);
        }
        return false;
    }
    jushell_result_destroy(query_result);
    query_result = NULL;
    if (!jushell_commit_json_to_tree(
            committed,
            commit->schema,
            configuration,
            &path_builder,
            result)) {
        free(path_builder.segments);
        jushell_tree_destroy(committed);
        json_object_put(document);
        return false;
    }
    free(path_builder.segments);
    json_object_put(document);
    jushell_tree_destroy(commit->committed);
    commit->committed = committed;
    commit->current_revision = revision_id;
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
            candidate = jushell_tree_copy(commit->committed, NULL);
            if (candidate == NULL) {
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                return false;
            }
            jushell_tree_destroy(commit->candidate);
            commit->candidate = candidate;
            commit->candidate_base_revision = commit->current_revision;
            commit->dirty = false;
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
    commit->dirty =
        commit->candidate_base_revision != commit->current_revision ||
        !jushell_commit_trees_equal(commit->candidate, commit->committed);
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
    commit->candidate_validator = config->candidate_validator;
    commit->candidate_validator_context =
        config->candidate_validator_context;
    commit->apply = config->apply;
    commit->apply_context = config->apply_context;
    commit->finalize = config->finalize;
    commit->finalize_context = config->finalize_context;
    if (config->host_metadata_length != 0) {
        commit->host_metadata = malloc(config->host_metadata_length);
        if (commit->host_metadata == NULL) {
            if (result != NULL) {
                *result = jushell_result_create(
                    JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            }
            free(commit);
            return NULL;
        }
        memcpy(
            commit->host_metadata,
            config->host_metadata,
            config->host_metadata_length);
        commit->host_metadata_length = config->host_metadata_length;
    }

    commit->candidate = jushell_tree_create(config->schema, &tree_result);
    if (commit->candidate == NULL) {
        if (result != NULL) {
            *result = tree_result;
        } else {
            jushell_result_destroy(tree_result);
        }
        free(commit->host_metadata);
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
        free(commit->host_metadata);
        free(commit);
        return NULL;
    }
    jushell_result_destroy(tree_result);

    commit->store =
        jushell_state_store_open(config->state_directory, result);
    if (commit->store == NULL) {
        jushell_tree_destroy(commit->candidate);
        jushell_tree_destroy(commit->committed);
        free(commit->host_metadata);
        free(commit);
        return NULL;
    }
    if (!jushell_commit_load_current(commit, result)) {
        jushell_commit_context_close(commit);
        return NULL;
    }
    if (!jushell_commit_load_candidate(commit, result)) {
        jushell_commit_context_close(commit);
        return NULL;
    }
    if (!jushell_commit_load_history(commit, result)) {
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

size_t
jushell_commit_context_history_count(
    const jushell_commit_context *commit)
{
    return commit == NULL ? 0 : commit->history_count;
}

const jushell_history_entry *
jushell_commit_context_history_entry(
    const jushell_commit_context *commit,
    size_t index)
{
    if (commit == NULL || index >= commit->history_count) {
        return NULL;
    }
    return &commit->history[index];
}

uint64_t
jushell_history_entry_revision_id(
    const jushell_history_entry *entry)
{
    return entry == NULL ? 0 : entry->revision_id;
}

uint64_t
jushell_history_entry_parent_id(
    const jushell_history_entry *entry)
{
    return entry == NULL ? 0 : entry->parent_id;
}

const char *
jushell_history_entry_committed_at(
    const jushell_history_entry *entry)
{
    return entry == NULL ? NULL : entry->committed_at;
}

const char *
jushell_history_entry_checksum(
    const jushell_history_entry *entry)
{
    return entry == NULL ? NULL : entry->checksum;
}

const char *
jushell_history_entry_metadata(
    const jushell_history_entry *entry,
    size_t *length)
{
    if (entry == NULL) {
        if (length != NULL) {
            *length = 0;
        }
        return NULL;
    }
    if (length != NULL) {
        *length = entry->metadata_length;
    }
    return entry->metadata;
}

bool
jushell_history_entry_is_current(
    const jushell_history_entry *entry)
{
    return entry != NULL && entry->current;
}

static jushell_result *
jushell_commit_mutation_guard(const jushell_commit_context *commit)
{
    jushell_result *pending_result = NULL;

    if (jushell_state_store_document_exists(
            commit->store, "pending.json", &pending_result)) {
        jushell_result_destroy(pending_result);
        return jushell_commit_error(
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "pending commit must be recovered before mutation");
    }
    if (jushell_result_status(pending_result) != JUSHELL_STATUS_OK) {
        return pending_result;
    }
    jushell_result_destroy(pending_result);
    return NULL;
}

static bool
jushell_commit_validate_required_node(
    const jushell_tree *tree,
    const jushell_node_desc *schema,
    jushell_commit_path_builder *path_builder,
    jushell_result **result)
{
    jushell_path *path = NULL;
    jushell_result *query_result = NULL;
    bool present;
    jushell_node_kind kind;
    size_t index = 0;
    const char *child_name;

    path = jushell_commit_path_current(path_builder, &query_result);
    if (path == NULL) {
        if (result != NULL) {
            *result = query_result;
        } else {
            jushell_result_destroy(query_result);
        }
        return false;
    }
    present = jushell_tree_contains(tree, path);
    if (!present) {
        if (!schema->required) {
            jushell_path_destroy(path);
            return true;
        }
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_VALIDATION_FAILED,
                "required configuration field is missing");
            (void)jushell_result_set_path(result == NULL ? NULL : *result,
                                          jushell_path_text(path));
        }
        jushell_path_destroy(path);
        return false;
    }
    kind = jushell_tree_kind_at(tree, path, &query_result);
    if (kind == 0) {
        if (result != NULL) {
            *result = query_result;
        } else {
            jushell_result_destroy(query_result);
        }
        jushell_path_destroy(path);
        return false;
    }
    jushell_result_destroy(query_result);
    query_result = NULL;
    if (kind != schema->kind) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_VALIDATION_FAILED,
                "configuration node has the wrong structure");
            (void)jushell_result_set_path(
                *result, jushell_path_text(path));
        }
        jushell_path_destroy(path);
        return false;
    }

    if (schema->kind == JUSHELL_NODE_LEAF) {
        const jushell_value *value =
            jushell_tree_get(tree, path, &query_result);
        bool valid = value != NULL &&
                     jushell_value_type(value) == schema->leaf_type;

        if (valid && schema->leaf_type == JUSHELL_LEAF_ENUM) {
            size_t value_length = 0;
            const char *value_text =
                jushell_value_as_string(value, &value_length);
            valid = false;
            for (size_t i = 0; i < schema->enum_count; ++i) {
                if (strlen(schema->enum_values[i]) == value_length &&
                    memcmp(
                        schema->enum_values[i],
                        value_text,
                        value_length) == 0) {
                    valid = true;
                    break;
                }
            }
        }
        if (!valid) {
            jushell_result_destroy(query_result);
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_VALIDATION_FAILED,
                    "configuration leaf is invalid");
                (void)jushell_result_set_path(
                    *result, jushell_path_text(path));
            }
            jushell_path_destroy(path);
            return false;
        }
        jushell_result_destroy(query_result);
        query_result = NULL;
        if (schema->validator != NULL) {
            jushell_status callback_status;
            jushell_result *callback_result =
                jushell_result_create(JUSHELL_STATUS_OK, NULL);

            if (callback_result == NULL) {
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                jushell_path_destroy(path);
                return false;
            }
            callback_status = schema->validator(
                schema->validator_context,
                path,
                value,
                value,
                callback_result);
            if (callback_status != JUSHELL_STATUS_OK) {
                if (jushell_result_status(callback_result) ==
                    JUSHELL_STATUS_OK) {
                    jushell_result_fail(
                        callback_result,
                        callback_status,
                        "node validation failed");
                }
                (void)jushell_result_set_path(
                    callback_result, jushell_path_text(path));
                if (result != NULL) {
                    *result = callback_result;
                } else {
                    jushell_result_destroy(callback_result);
                }
                jushell_path_destroy(path);
                return false;
            }
            jushell_result_destroy(callback_result);
        }
    }

    if (schema->kind == JUSHELL_NODE_OBJECT) {
        for (index = 0; index < schema->child_count; ++index) {
            if (!jushell_commit_path_append(
                    path_builder, schema->children[index].name)) {
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                jushell_path_destroy(path);
                return false;
            }
            if (!jushell_commit_validate_required_node(
                    tree,
                    &schema->children[index],
                    path_builder,
                    result)) {
                --path_builder->count;
                jushell_path_destroy(path);
                return false;
            }
            --path_builder->count;
        }
    } else if (schema->kind == JUSHELL_NODE_MAP) {
        while ((child_name = jushell_tree_child_name_at(
                    tree, path, index)) != NULL) {
            if (schema->map_key_validator != NULL) {
                jushell_result *key_result =
                    jushell_result_create(JUSHELL_STATUS_OK, NULL);
                jushell_status key_status;

                if (key_result == NULL) {
                    if (result != NULL) {
                        *result = jushell_commit_error(
                            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                    }
                    jushell_path_destroy(path);
                    return false;
                }
                key_status = schema->map_key_validator(
                    schema->map_key_validator_context,
                    child_name,
                    strlen(child_name),
                    key_result);
                if (key_status != JUSHELL_STATUS_OK) {
                    if (jushell_result_status(key_result) ==
                        JUSHELL_STATUS_OK) {
                        jushell_result_fail(
                            key_result,
                            key_status,
                            "map-key validation failed");
                    }
                    if (result != NULL) {
                        *result = key_result;
                    } else {
                        jushell_result_destroy(key_result);
                    }
                    jushell_path_destroy(path);
                    return false;
                }
                jushell_result_destroy(key_result);
            }
            if (!jushell_commit_path_append(path_builder, child_name)) {
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                jushell_path_destroy(path);
                return false;
            }
            if (!jushell_commit_validate_required_node(
                    tree,
                    schema->dynamic_child,
                    path_builder,
                    result)) {
                --path_builder->count;
                jushell_path_destroy(path);
                return false;
            }
            --path_builder->count;
            ++index;
        }
    } else if (schema->kind == JUSHELL_NODE_LIST) {
        while ((child_name = jushell_tree_child_name_at(
                    tree, path, index)) != NULL) {
            if (!jushell_commit_path_append(path_builder, child_name)) {
                if (result != NULL) {
                    *result = jushell_commit_error(
                        JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
                }
                jushell_path_destroy(path);
                return false;
            }
            if (!jushell_commit_validate_required_node(
                    tree,
                    schema->list_item,
                    path_builder,
                    result)) {
                --path_builder->count;
                jushell_path_destroy(path);
                return false;
            }
            --path_builder->count;
            ++index;
        }
    }
    jushell_path_destroy(path);
    return true;
}

static jushell_result *
jushell_commit_validate_candidate_structure(
    const jushell_commit_context *commit)
{
    jushell_commit_path_builder path_builder = {NULL, 0, 0};
    jushell_result *result = NULL;
    bool valid = jushell_commit_validate_required_node(
        commit->candidate, commit->schema, &path_builder, &result);

    free(path_builder.segments);
    if (!valid) {
        return result != NULL
                   ? result
                   : jushell_commit_error(
                         JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    jushell_result_destroy(result);
    return NULL;
}

static jushell_result *
jushell_commit_validate_whole_candidate(jushell_commit_context *commit)
{
    jushell_tree *candidate_snapshot;
    jushell_tree *committed_snapshot;
    jushell_result *callback_result;
    jushell_status callback_status;

    if (commit->candidate_validator == NULL) {
        return NULL;
    }
    candidate_snapshot = jushell_tree_copy(commit->candidate, NULL);
    committed_snapshot = jushell_tree_copy(commit->committed, NULL);
    if (candidate_snapshot == NULL || committed_snapshot == NULL) {
        jushell_tree_destroy(candidate_snapshot);
        jushell_tree_destroy(committed_snapshot);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    callback_result =
        jushell_result_create(JUSHELL_STATUS_OK, NULL);
    if (callback_result == NULL) {
        jushell_tree_destroy(candidate_snapshot);
        jushell_tree_destroy(committed_snapshot);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    callback_status = commit->candidate_validator(
        commit->candidate_validator_context,
        candidate_snapshot,
        committed_snapshot,
        callback_result);
    jushell_tree_destroy(candidate_snapshot);
    jushell_tree_destroy(committed_snapshot);
    if (callback_status == JUSHELL_STATUS_OK) {
        jushell_result_destroy(callback_result);
        return NULL;
    }
    if (jushell_result_status(callback_result) == JUSHELL_STATUS_OK) {
        jushell_result_fail(
            callback_result,
            callback_status,
            "whole candidate validation failed");
    }
    return callback_result;
}

static jushell_result *
jushell_commit_run_apply(jushell_commit_context *commit)
{
    jushell_tree *candidate_snapshot;
    jushell_tree *committed_snapshot;
    jushell_result *callback_result;
    jushell_status callback_status;

    if (commit->apply == NULL) {
        return NULL;
    }
    candidate_snapshot = jushell_tree_copy(commit->candidate, NULL);
    committed_snapshot = jushell_tree_copy(commit->committed, NULL);
    if (candidate_snapshot == NULL || committed_snapshot == NULL) {
        jushell_tree_destroy(candidate_snapshot);
        jushell_tree_destroy(committed_snapshot);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    callback_result =
        jushell_result_create(JUSHELL_STATUS_OK, NULL);
    if (callback_result == NULL) {
        jushell_tree_destroy(candidate_snapshot);
        jushell_tree_destroy(committed_snapshot);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    callback_status = commit->apply(
        commit->apply_context,
        commit,
        candidate_snapshot,
        committed_snapshot,
        callback_result);
    jushell_tree_destroy(candidate_snapshot);
    jushell_tree_destroy(committed_snapshot);
    if (callback_status == JUSHELL_STATUS_OK) {
        jushell_result_destroy(callback_result);
        return NULL;
    }
    jushell_result_fail(
        callback_result,
        JUSHELL_STATUS_APPLY_FAILED,
        "consumer apply failed");
    return callback_result;
}

static jushell_result *
jushell_commit_run_finalize(
    jushell_commit_context *commit,
    uint64_t revision_id)
{
    jushell_result *callback_result;
    jushell_status callback_status;

    if (commit->finalize == NULL) {
        return NULL;
    }
    callback_result =
        jushell_result_create(JUSHELL_STATUS_OK, NULL);
    if (callback_result == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    callback_status = commit->finalize(
        commit->finalize_context,
        commit,
        revision_id,
        callback_result);
    if (callback_status == JUSHELL_STATUS_OK) {
        jushell_result_destroy(callback_result);
        return NULL;
    }
    jushell_result_fail(
        callback_result,
        JUSHELL_STATUS_RECOVERY_REQUIRED,
        "finalize callback failed after publication");
    return callback_result;
}

jushell_result *
jushell_commit_context_commit(jushell_commit_context *commit)
{
    jushell_result *validation;
    jushell_result *operation_result;
    jushell_result *cleanup_result;
    jushell_result *pending_result = NULL;
    json_object *configuration = NULL;
    json_object *metadata = NULL;
    jushell_tree *committed_snapshot = NULL;
    char checksum[65];
    char committed_at[21];
    char *pending_document = NULL;
    char *revision_document = NULL;
    size_t pending_length = 0;
    size_t revision_length = 0;
    uint64_t revision_id;
    uint64_t parent_id;

    if (commit == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE, "commit context is required");
    }
    if (jushell_state_store_document_exists(
            commit->store, "pending.json", &pending_result)) {
        jushell_result_destroy(pending_result);
        return jushell_commit_error(
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "pending commit must be recovered before commit");
    }
    if (jushell_result_status(pending_result) != JUSHELL_STATUS_OK) {
        return pending_result;
    }
    jushell_result_destroy(pending_result);
    if (!commit->dirty) {
        return jushell_commit_error(
            JUSHELL_STATUS_NO_CHANGES, "candidate has no changes");
    }
    validation = jushell_commit_validate_candidate_structure(commit);
    if (validation != NULL) {
        return validation;
    }
    validation = jushell_commit_validate_whole_candidate(commit);
    if (validation != NULL) {
        return validation;
    }
    if (commit->current_revision == UINT64_MAX) {
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR,
            "revision identifier space is exhausted");
    }
    parent_id = commit->current_revision;
    revision_id = parent_id + 1;
    configuration = jushell_commit_tree_json(
        commit->candidate, &operation_result);
    if (configuration == NULL) {
        return operation_result;
    }
    if (!jushell_commit_checksum(configuration, checksum)) {
        json_object_put(configuration);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR,
            "candidate checksum could not be calculated");
    }
    metadata = jushell_commit_metadata_json(commit, &operation_result);
    if (metadata == NULL) {
        json_object_put(configuration);
        return operation_result;
    }
    if (!jushell_commit_timestamp(committed_at)) {
        json_object_put(metadata);
        json_object_put(configuration);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR,
            "commit timestamp could not be created");
    }
    committed_snapshot = jushell_tree_copy(commit->candidate, NULL);
    if (committed_snapshot == NULL) {
        json_object_put(metadata);
        json_object_put(configuration);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }

    pending_document = jushell_commit_pending_json(
        configuration,
        "prepared",
        revision_id,
        parent_id,
        committed_at,
        checksum,
        metadata,
        &pending_length,
        &operation_result);
    if (pending_document == NULL) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    operation_result = jushell_state_store_write_document(
        commit->store,
        "pending.json",
        pending_document,
        pending_length);
    free(pending_document);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    jushell_result_destroy(operation_result);

    operation_result = jushell_commit_run_apply(commit);
    if (operation_result != NULL) {
        cleanup_result = jushell_state_store_remove_document(
            commit->store, "pending.json");
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        if (jushell_result_status(cleanup_result) != JUSHELL_STATUS_OK) {
            jushell_result_destroy(operation_result);
            jushell_result_fail(
                cleanup_result,
                JUSHELL_STATUS_RECOVERY_REQUIRED,
                "apply failed and pending commit cleanup failed");
            return cleanup_result;
        }
        jushell_result_destroy(cleanup_result);
        return operation_result;
    }

    pending_document = jushell_commit_pending_json(
        configuration,
        "applied",
        revision_id,
        parent_id,
        committed_at,
        checksum,
        metadata,
        &pending_length,
        &operation_result);
    if (pending_document == NULL) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    operation_result = jushell_state_store_write_document(
        commit->store,
        "pending.json",
        pending_document,
        pending_length);
    free(pending_document);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    jushell_result_destroy(operation_result);

    revision_document = jushell_commit_publication_json(
        configuration,
        revision_id,
        parent_id,
        committed_at,
        checksum,
        metadata,
        &revision_length,
        &operation_result);
    if (revision_document == NULL) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    operation_result = jushell_state_store_write_revision(
        commit->store,
        revision_id,
        revision_document,
        revision_length);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        free(revision_document);
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    jushell_result_destroy(operation_result);

    operation_result = jushell_state_store_write_document(
        commit->store,
        "current.json",
        revision_document,
        revision_length);
    free(revision_document);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    jushell_result_destroy(operation_result);

    operation_result = jushell_state_store_remove_document(
        commit->store, "candidate.json");
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    jushell_result_destroy(operation_result);
    jushell_tree_destroy(commit->committed);
    commit->committed = committed_snapshot;
    commit->current_revision = revision_id;
    commit->candidate_base_revision = revision_id;
    commit->dirty = false;

    pending_document = jushell_commit_pending_json(
        configuration,
        "published",
        revision_id,
        parent_id,
        committed_at,
        checksum,
        metadata,
        &pending_length,
        &operation_result);
    if (pending_document == NULL) {
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    operation_result = jushell_state_store_write_document(
        commit->store,
        "pending.json",
        pending_document,
        pending_length);
    free(pending_document);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    jushell_result_destroy(operation_result);

    operation_result = jushell_commit_run_finalize(commit, revision_id);
    if (operation_result != NULL) {
        json_object_put(metadata);
        json_object_put(configuration);
        return operation_result;
    }
    cleanup_result = jushell_state_store_remove_document(
        commit->store, "pending.json");
    if (jushell_result_status(cleanup_result) != JUSHELL_STATUS_OK) {
        json_object_put(metadata);
        json_object_put(configuration);
        jushell_result_fail(
            cleanup_result,
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "published commit cleanup failed");
        return cleanup_result;
    }
    jushell_result_destroy(cleanup_result);

    {
        bool retention_failed = false;
        bool history_failed = false;
        bool temporary_cleanup_failed = false;

        cleanup_result = jushell_commit_prune_history(commit);
        if (cleanup_result != NULL) {
            retention_failed =
                jushell_result_status(cleanup_result) != JUSHELL_STATUS_OK;
            jushell_result_destroy(cleanup_result);
        }
        cleanup_result = NULL;
        if (!jushell_commit_load_history(commit, &cleanup_result)) {
            history_failed = true;
            jushell_result_destroy(cleanup_result);
        }
        cleanup_result =
            jushell_state_store_cleanup_temporary_files(commit->store);
        temporary_cleanup_failed =
            jushell_result_status(cleanup_result) != JUSHELL_STATUS_OK;
        jushell_result_destroy(cleanup_result);
        json_object_put(metadata);
        json_object_put(configuration);

        operation_result = jushell_commit_error(
            JUSHELL_STATUS_OK, "commit published");
        if (retention_failed) {
            (void)jushell_result_add_warning(
                operation_result, "revision retention cleanup failed");
        }
        if (history_failed) {
            (void)jushell_result_add_warning(
                operation_result, "revision history refresh failed");
        }
        if (temporary_cleanup_failed) {
            (void)jushell_result_add_warning(
                operation_result, "temporary state cleanup failed");
        }
        return operation_result;
    }
}

jushell_result *
jushell_commit_context_rollback(
    jushell_commit_context *commit,
    size_t relative)
{
    jushell_result *guard;
    jushell_tree *working;
    uint64_t revision_id;

    if (commit == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context is required");
    }
    guard = jushell_commit_mutation_guard(commit);
    if (guard != NULL) {
        return guard;
    }
    if (relative >= commit->history_count) {
        return jushell_commit_error(
            JUSHELL_STATUS_REVISION_NOT_FOUND,
            "rollback revision was not found");
    }
    revision_id = commit->history[relative].revision_id;
    working = jushell_commit_load_revision_tree(commit, revision_id, &guard);
    if (working == NULL) {
        return guard;
    }
    return jushell_commit_accept_rollback(
        commit, working, revision_id);
}

jushell_result *
jushell_commit_context_rollback_to(
    jushell_commit_context *commit,
    uint64_t revision_id)
{
    jushell_result *guard;
    jushell_result *load_result = NULL;
    jushell_tree *working;
    bool retained = false;

    if (commit == NULL || revision_id == 0) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context and revision ID are required");
    }
    guard = jushell_commit_mutation_guard(commit);
    if (guard != NULL) {
        return guard;
    }
    for (size_t i = 0; i < commit->history_count; ++i) {
        if (commit->history[i].revision_id == revision_id) {
            retained = true;
            break;
        }
    }
    if (!retained) {
        return jushell_commit_error(
            JUSHELL_STATUS_REVISION_NOT_FOUND,
            "rollback revision was not found");
    }
    working = jushell_commit_load_revision_tree(
        commit, revision_id, &load_result);
    if (working == NULL) {
        return load_result;
    }
    return jushell_commit_accept_rollback(
        commit, working, revision_id);
}

jushell_result *
jushell_commit_context_discard(jushell_commit_context *commit)
{
    jushell_result *guard;
    jushell_result *serialization_result = NULL;
    jushell_result *write_result;
    jushell_tree *working;
    char *document;
    size_t length;

    if (commit == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context is required");
    }
    guard = jushell_commit_mutation_guard(commit);
    if (guard != NULL) {
        return guard;
    }
    working = jushell_tree_copy(commit->committed, NULL);
    if (working == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    document = jushell_commit_candidate_json(
        working,
        commit->current_revision,
        &length,
        &serialization_result);
    if (document == NULL) {
        jushell_tree_destroy(working);
        return serialization_result;
    }
    write_result = jushell_state_store_write_document(
        commit->store, "candidate.json", document, length);
    free(document);
    if (jushell_result_status(write_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(working);
        return write_result;
    }
    jushell_result_destroy(write_result);
    jushell_tree_destroy(commit->candidate);
    commit->candidate = working;
    commit->candidate_base_revision = commit->current_revision;
    commit->dirty = false;
    return jushell_commit_error(
        JUSHELL_STATUS_OK, "candidate discarded");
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
    jushell_result *guard;

    if (commit == NULL || path == NULL || value == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context, path, and value are required");
    }
    guard = jushell_commit_mutation_guard(commit);
    if (guard != NULL) {
        return guard;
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
    jushell_result *guard;

    if (commit == NULL || path == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context and path are required");
    }
    guard = jushell_commit_mutation_guard(commit);
    if (guard != NULL) {
        return guard;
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
    jushell_result *guard;

    if (commit == NULL || path == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context and path are required");
    }
    guard = jushell_commit_mutation_guard(commit);
    if (guard != NULL) {
        return guard;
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
    jushell_commit_history_clear(commit);
    free(commit->host_metadata);
    free(commit);
}
#endif

#endif
