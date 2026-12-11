#ifndef JUSHELL_REVISION_H
#define JUSHELL_REVISION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <jushell/state.h>
#include <jushell/tree.h>

typedef struct jushell_history_entry jushell_history_entry;
typedef struct jushell_revision_history jushell_revision_history;

/*
 * Revision History is newest first and includes the current Revision.
 * Returned entries remain valid until the history is destroyed.
 */
JUSHELL_PUBLIC jushell_revision_history *
jushell_revision_history_load(
    jushell_state_store *store,
    uint64_t current_revision,
    jushell_result **result);

JUSHELL_PUBLIC size_t
jushell_revision_history_count(
    const jushell_revision_history *history);

JUSHELL_PUBLIC const jushell_history_entry *
jushell_revision_history_entry(
    const jushell_revision_history *history,
    size_t index);

JUSHELL_PUBLIC bool
jushell_revision_history_contains(
    const jushell_revision_history *history,
    uint64_t revision_id);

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
 * The positive retention limit counts the current Revision and all retained
 * prior Revisions. Cleanup failures are returned for the caller to report
 * without reversing an already published Commit.
 */
JUSHELL_PUBLIC jushell_result *
jushell_revision_history_prune(
    jushell_revision_history *history,
    jushell_state_store *store,
    size_t retention_limit);

/*
 * Loads the current Revision document as Committed Configuration and returns
 * its stable Revision ID.
 */
JUSHELL_PUBLIC jushell_tree *
jushell_revision_load_current(
    jushell_state_store *store,
    const jushell_node_desc *schema,
    uint64_t *revision_id,
    jushell_result **result);

/*
 * Loads a retained Revision. The current Revision can be loaded from the
 * supplied Committed Configuration; prior Revisions are read from storage.
 */
JUSHELL_PUBLIC jushell_tree *
jushell_revision_load(
    jushell_state_store *store,
    const jushell_node_desc *schema,
    const jushell_tree *current,
    uint64_t current_revision,
    uint64_t revision_id,
    jushell_result **result);

JUSHELL_PUBLIC bool
jushell_revision_checksum(
    const jushell_tree *configuration,
    char checksum[65],
    jushell_result **result);

/*
 * Creates a complete v1 Revision envelope. Host metadata must be a JSON object.
 * The returned JSON is NUL-terminated; length excludes the terminator.
 */
JUSHELL_PUBLIC char *
jushell_revision_document_create(
    const jushell_tree *configuration,
    uint64_t revision_id,
    uint64_t parent_id,
    const char *committed_at,
    const void *host_metadata,
    size_t host_metadata_length,
    size_t *length,
    jushell_result **result);

JUSHELL_PUBLIC void
jushell_revision_history_destroy(jushell_revision_history *history);

#if defined(JUSHELL_REVISION_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#include <json-c/json.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct jushell_history_entry {
    uint64_t revision_id;
    uint64_t parent_id;
    char *committed_at;
    char *checksum;
    char *metadata;
    size_t metadata_length;
    bool current;
};

struct jushell_revision_history {
    jushell_history_entry *entries;
    size_t count;
};

static jushell_result *
jushell_revision_error(jushell_status status, const char *message)
{
    return jushell_result_create(status, message);
}

static bool
jushell_revision_json_has_type(
    json_object *object,
    json_type expected)
{
    return object != NULL && json_object_get_type(object) == expected;
}

static bool
jushell_revision_json_string(
    json_object *object,
    const char **text,
    size_t *length)
{
    if (!jushell_revision_json_has_type(object, json_type_string)) {
        return false;
    }
    *text = json_object_get_string(object);
    *length = (size_t)json_object_get_string_len(object);
    return *text != NULL;
}

static bool
jushell_revision_checksum_is_valid(
    const char *checksum,
    size_t length)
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
jushell_revision_copy_text(const char *text, size_t length)
{
    char *copy = malloc(length + 1);

    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

static json_object *
jushell_revision_parse_json(
    const char *bytes,
    size_t length,
    jushell_status malformed_status,
    const char *malformed_message,
    jushell_result **result)
{
    char *terminated;
    json_tokener *tokener;
    json_object *parsed;
    enum json_tokener_error parse_error;

    if (bytes == NULL || length > INT_MAX ||
        memchr(bytes, '\0', length) != NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                malformed_status, malformed_message);
        }
        return NULL;
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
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
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    parsed = json_tokener_parse_ex(tokener, terminated, (int)length);
    parse_error = json_tokener_get_error(tokener);
    if (parse_error != json_tokener_success ||
        json_tokener_get_parse_end(tokener) != length ||
        !jushell_revision_json_has_type(parsed, json_type_object)) {
        json_tokener_free(tokener);
        json_object_put(parsed);
        free(terminated);
        if (result != NULL) {
            *result = jushell_revision_error(
                malformed_status, malformed_message);
        }
        return NULL;
    }
    json_tokener_free(tokener);
    free(terminated);
    return parsed;
}

static json_object *
jushell_revision_read_json(
    jushell_state_store *store,
    const char *name,
    jushell_result **result)
{
    jushell_state_document *document;
    jushell_result *read_result = NULL;
    const char *bytes;
    size_t length;

    document = jushell_state_store_read_document(
        store, name, &read_result);
    if (document == NULL) {
        if (result != NULL) {
            *result = read_result;
        } else {
            jushell_result_destroy(read_result);
        }
        return NULL;
    }
    bytes = jushell_state_document_bytes(document, &length);
    {
        json_object *parsed = jushell_revision_parse_json(
            bytes,
            length,
            JUSHELL_STATUS_STATE_CORRUPT,
            "revision document is malformed",
            result);
        jushell_state_document_destroy(document);
        return parsed;
    }
}

static void
jushell_history_entry_destroy(jushell_history_entry *entry)
{
    if (entry == NULL) {
        return;
    }
    free(entry->committed_at);
    free(entry->checksum);
    free(entry->metadata);
    memset(entry, 0, sizeof(*entry));
}

static bool
jushell_revision_entry_from_json(
    json_object *document,
    bool current,
    uint64_t expected_revision_id,
    jushell_history_entry *entry,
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

    memset(entry, 0, sizeof(*entry));
    if (!json_object_object_get_ex(
            document, "format_version", &format_version) ||
        !jushell_revision_json_has_type(format_version, json_type_int) ||
        !json_object_object_get_ex(document, "revision", &revision) ||
        !jushell_revision_json_has_type(revision, json_type_object) ||
        !json_object_object_get_ex(revision, "id", &id) ||
        !jushell_revision_json_has_type(id, json_type_int) ||
        json_object_get_int64(id) <= 0 ||
        !json_object_object_get_ex(revision, "parent_id", &parent) ||
        !json_object_object_get_ex(
            revision, "committed_at", &committed_at) ||
        !jushell_revision_json_string(
            committed_at, &committed_at_text, &committed_at_length) ||
        committed_at_length == 0 ||
        !json_object_object_get_ex(revision, "checksum", &checksum) ||
        !jushell_revision_json_string(
            checksum, &checksum_text, &checksum_length) ||
        !jushell_revision_checksum_is_valid(
            checksum_text, checksum_length) ||
        !json_object_object_get_ex(revision, "metadata", &metadata) ||
        !jushell_revision_json_has_type(metadata, json_type_object)) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision metadata is malformed");
        }
        return false;
    }
    if (json_object_get_int64(format_version) != 1) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_UNSUPPORTED_STATE_VERSION,
                "revision state version is unsupported");
        }
        return false;
    }
    revision_id = json_object_get_uint64(id);
    if (expected_revision_id != 0 &&
        revision_id != expected_revision_id) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision identifier does not match its document");
        }
        return false;
    }
    if (json_object_get_type(parent) != json_type_null) {
        if (!jushell_revision_json_has_type(parent, json_type_int) ||
            json_object_get_int64(parent) <= 0) {
            if (result != NULL) {
                *result = jushell_revision_error(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "revision parent is malformed");
            }
            return false;
        }
        parent_id = json_object_get_uint64(parent);
    }
    if (parent_id >= revision_id) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision parent is invalid");
        }
        return false;
    }
    metadata_text =
        json_object_to_json_string_ext(metadata, JSON_C_TO_STRING_PLAIN);
    if (metadata_text == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision metadata could not be serialized");
        }
        return false;
    }
    entry->revision_id = revision_id;
    entry->parent_id = parent_id;
    entry->current = current;
    entry->committed_at = jushell_revision_copy_text(
        committed_at_text, committed_at_length);
    entry->checksum = jushell_revision_copy_text(
        checksum_text, checksum_length);
    entry->metadata_length = strlen(metadata_text);
    entry->metadata = jushell_revision_copy_text(
        metadata_text, entry->metadata_length);
    if (entry->committed_at == NULL || entry->checksum == NULL ||
        entry->metadata == NULL) {
        jushell_history_entry_destroy(entry);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    return true;
}

static bool
jushell_revision_history_append(
    jushell_revision_history *history,
    jushell_history_entry *entry,
    jushell_result **result)
{
    jushell_history_entry *entries = realloc(
        history->entries,
        (history->count + 1) * sizeof(*history->entries));

    if (entries == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return false;
    }
    history->entries = entries;
    history->entries[history->count] = *entry;
    memset(entry, 0, sizeof(*entry));
    ++history->count;
    return true;
}

jushell_revision_history *
jushell_revision_history_load(
    jushell_state_store *store,
    uint64_t current_revision,
    jushell_result **result)
{
    jushell_revision_history *history;
    uint64_t revision_id;

    if (result != NULL) {
        *result = NULL;
    }
    if (store == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INVALID_VALUE, "state store is required");
        }
        return NULL;
    }
    history = calloc(1, sizeof(*history));
    if (history == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    for (revision_id = current_revision;
         revision_id > 0;
         --revision_id) {
        jushell_result *read_result = NULL;
        json_object *document = NULL;
        jushell_history_entry entry;

        if (revision_id == current_revision) {
            document = jushell_revision_read_json(
                store, "current.json", result);
        } else {
            jushell_state_document *state_document =
                jushell_state_store_read_revision(
                    store, revision_id, &read_result);
            const char *bytes;
            size_t length;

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
                jushell_revision_history_destroy(history);
                return NULL;
            }
            bytes = jushell_state_document_bytes(
                state_document, &length);
            document = jushell_revision_parse_json(
                bytes,
                length,
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision document is malformed",
                result);
            jushell_state_document_destroy(state_document);
        }
        if (document == NULL ||
            !jushell_revision_entry_from_json(
                document,
                revision_id == current_revision,
                revision_id,
                &entry,
                result) ||
            !jushell_revision_history_append(
                history, &entry, result)) {
            json_object_put(document);
            jushell_history_entry_destroy(&entry);
            jushell_revision_history_destroy(history);
            return NULL;
        }
        json_object_put(document);
    }
    if (result != NULL) {
        *result = jushell_revision_error(
            JUSHELL_STATUS_OK, "revision history loaded");
    }
    return history;
}

size_t
jushell_revision_history_count(
    const jushell_revision_history *history)
{
    return history == NULL ? 0 : history->count;
}

const jushell_history_entry *
jushell_revision_history_entry(
    const jushell_revision_history *history,
    size_t index)
{
    if (history == NULL || index >= history->count) {
        return NULL;
    }
    return &history->entries[index];
}

bool
jushell_revision_history_contains(
    const jushell_revision_history *history,
    uint64_t revision_id)
{
    if (history == NULL || revision_id == 0) {
        return false;
    }
    for (size_t i = 0; i < history->count; ++i) {
        if (history->entries[i].revision_id == revision_id) {
            return true;
        }
    }
    return false;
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

jushell_result *
jushell_revision_history_prune(
    jushell_revision_history *history,
    jushell_state_store *store,
    size_t retention_limit)
{
    size_t keep_prior_entries =
        retention_limit > 0 ? retention_limit - 1 : 0;

    if (history == NULL || store == NULL) {
        return jushell_revision_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "revision history and state store are required");
    }
    for (size_t i = keep_prior_entries;
         i < history->count;
         ++i) {
        jushell_result *result = jushell_state_store_remove_revision(
            store, history->entries[i].revision_id);

        if (jushell_result_status(result) != JUSHELL_STATUS_OK) {
            return result;
        }
        jushell_result_destroy(result);
    }
    return NULL;
}

static bool
jushell_revision_tree_matches_checksum(
    const jushell_tree *tree,
    const char *expected)
{
    char calculated[65];
    jushell_result *result = NULL;

    if (!jushell_revision_checksum(tree, calculated, &result)) {
        jushell_result_destroy(result);
        return false;
    }
    jushell_result_destroy(result);
    return memcmp(expected, calculated, 64) == 0;
}

static jushell_tree *
jushell_revision_load_document(
    json_object *document,
    const jushell_node_desc *schema,
    uint64_t expected_revision_id,
    jushell_result **result)
{
    json_object *configuration = NULL;
    jushell_history_entry entry;
    const char *configuration_text;
    size_t configuration_length;
    jushell_tree *tree;

    if (!jushell_revision_entry_from_json(
            document,
            false,
            expected_revision_id,
            &entry,
            result)) {
        return NULL;
    }
    if (!json_object_object_get_ex(
            document, "configuration", &configuration) ||
        !jushell_revision_json_has_type(
            configuration, json_type_object)) {
        jushell_history_entry_destroy(&entry);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision configuration is malformed");
        }
        return NULL;
    }
    configuration_text = json_object_to_json_string_ext(
        configuration, JSON_C_TO_STRING_PLAIN);
    if (configuration_text == NULL) {
        jushell_history_entry_destroy(&entry);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision configuration could not be serialized");
        }
        return NULL;
    }
    configuration_length = strlen(configuration_text);
    tree = jushell_tree_from_json(
        schema, configuration_text, configuration_length, result);
    if (tree == NULL) {
        jushell_history_entry_destroy(&entry);
        return NULL;
    }
    if (!jushell_revision_tree_matches_checksum(
            tree, entry.checksum)) {
        jushell_tree_destroy(tree);
        jushell_history_entry_destroy(&entry);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "revision checksum is invalid");
        }
        return NULL;
    }
    jushell_history_entry_destroy(&entry);
    return tree;
}

jushell_tree *
jushell_revision_load_current(
    jushell_state_store *store,
    const jushell_node_desc *schema,
    uint64_t *revision_id,
    jushell_result **result)
{
    json_object *document;
    json_object *revision = NULL;
    json_object *id = NULL;
    uint64_t loaded_revision_id;
    jushell_tree *tree;

    if (result != NULL) {
        *result = NULL;
    }
    if (revision_id != NULL) {
        *revision_id = 0;
    }
    if (store == NULL || schema == NULL || revision_id == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "state store, schema, and revision ID output are required");
        }
        return NULL;
    }
    document = jushell_revision_read_json(
        store, "current.json", result);
    if (document == NULL) {
        return NULL;
    }
    if (!json_object_object_get_ex(document, "revision", &revision) ||
        !jushell_revision_json_has_type(revision, json_type_object) ||
        !json_object_object_get_ex(revision, "id", &id) ||
        !jushell_revision_json_has_type(id, json_type_int) ||
        json_object_get_int64(id) <= 0) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "current revision metadata is malformed");
        }
        return NULL;
    }
    loaded_revision_id = json_object_get_uint64(id);
    tree = jushell_revision_load_document(
        document, schema, loaded_revision_id, result);
    json_object_put(document);
    if (tree != NULL) {
        *revision_id = loaded_revision_id;
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_OK, "current revision loaded");
        }
    }
    return tree;
}

jushell_tree *
jushell_revision_load(
    jushell_state_store *store,
    const jushell_node_desc *schema,
    const jushell_tree *current,
    uint64_t current_revision,
    uint64_t revision_id,
    jushell_result **result)
{
    jushell_state_document *state_document;
    jushell_result *read_result = NULL;
    const char *bytes;
    size_t length;
    json_object *document;
    jushell_tree *tree;

    if (result != NULL) {
        *result = NULL;
    }
    if (store == NULL || schema == NULL || revision_id == 0) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "state store, schema, and revision ID are required");
        }
        return NULL;
    }
    if (revision_id == current_revision) {
        return jushell_tree_copy(current, result);
    }
    state_document = jushell_state_store_read_revision(
        store, revision_id, &read_result);
    if (state_document == NULL) {
        if (result != NULL) {
            *result = read_result;
        } else {
            jushell_result_destroy(read_result);
        }
        return NULL;
    }
    bytes = jushell_state_document_bytes(state_document, &length);
    document = jushell_revision_parse_json(
        bytes,
        length,
        JUSHELL_STATUS_STATE_CORRUPT,
        "revision document is malformed",
        result);
    jushell_state_document_destroy(state_document);
    if (document == NULL) {
        return NULL;
    }
    tree = jushell_revision_load_document(
        document, schema, revision_id, result);
    json_object_put(document);
    if (tree != NULL && result != NULL) {
        *result = jushell_revision_error(
            JUSHELL_STATUS_OK, "revision loaded");
    }
    return tree;
}

typedef struct jushell_revision_sha256 {
    uint32_t state[8];
    uint64_t bit_count;
    unsigned char block[64];
    size_t block_length;
} jushell_revision_sha256;

static uint32_t
jushell_revision_rotate_right(uint32_t value, unsigned int count)
{
    return (value >> count) | (value << (32u - count));
}

static void
jushell_revision_sha256_transform(
    jushell_revision_sha256 *context,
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
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t words[64];

    for (size_t i = 0; i < 16; ++i) {
        words[i] =
            ((uint32_t)block[i * 4] << 24) |
            ((uint32_t)block[i * 4 + 1] << 16) |
            ((uint32_t)block[i * 4 + 2] << 8) |
            (uint32_t)block[i * 4 + 3];
    }
    for (size_t i = 16; i < 64; ++i) {
        uint32_t s0 =
            jushell_revision_rotate_right(words[i - 15], 7) ^
            jushell_revision_rotate_right(words[i - 15], 18) ^
            (words[i - 15] >> 3);
        uint32_t s1 =
            jushell_revision_rotate_right(words[i - 2], 17) ^
            jushell_revision_rotate_right(words[i - 2], 19) ^
            (words[i - 2] >> 10);
        words[i] = words[i - 16] + s0 + words[i - 7] + s1;
    }
    {
        uint32_t a = context->state[0];
        uint32_t b = context->state[1];
        uint32_t c = context->state[2];
        uint32_t d = context->state[3];
        uint32_t e = context->state[4];
        uint32_t f = context->state[5];
        uint32_t g = context->state[6];
        uint32_t h = context->state[7];

        for (size_t i = 0; i < 64; ++i) {
            uint32_t s1 =
                jushell_revision_rotate_right(e, 6) ^
                jushell_revision_rotate_right(e, 11) ^
                jushell_revision_rotate_right(e, 25);
            uint32_t choice = (e & f) ^ (~e & g);
            uint32_t temporary1 =
                h + s1 + choice + constants[i] + words[i];
            uint32_t s0 =
                jushell_revision_rotate_right(a, 2) ^
                jushell_revision_rotate_right(a, 13) ^
                jushell_revision_rotate_right(a, 22);
            uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temporary2 = s0 + majority;

            h = g;
            g = f;
            f = e;
            e = d + temporary1;
            d = c;
            c = b;
            b = a;
            a = temporary1 + temporary2;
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
}

static void
jushell_revision_sha256_init(jushell_revision_sha256 *context)
{
    static const uint32_t initial[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    memcpy(context->state, initial, sizeof(initial));
    context->bit_count = 0;
    context->block_length = 0;
}

static void
jushell_revision_sha256_update(
    jushell_revision_sha256 *context,
    const unsigned char *bytes,
    size_t length)
{
    while (length > 0) {
        size_t available = sizeof(context->block) - context->block_length;
        size_t amount = length < available ? length : available;

        memcpy(context->block + context->block_length, bytes, amount);
        context->block_length += amount;
        context->bit_count += (uint64_t)amount * 8u;
        bytes += amount;
        length -= amount;
        if (context->block_length == sizeof(context->block)) {
            jushell_revision_sha256_transform(
                context, context->block);
            context->block_length = 0;
        }
    }
}

static void
jushell_revision_sha256_final(
    jushell_revision_sha256 *context,
    char hex[65])
{
    static const char digits[] = "0123456789abcdef";
    uint64_t bit_count = context->bit_count;
    size_t index = context->block_length;

    context->block[index++] = 0x80;
    if (index > 56) {
        memset(context->block + index, 0, 64 - index);
        jushell_revision_sha256_transform(context, context->block);
        index = 0;
    }
    memset(context->block + index, 0, 56 - index);
    for (size_t i = 0; i < 8; ++i) {
        context->block[63 - i] =
            (unsigned char)(bit_count >> (i * 8));
    }
    jushell_revision_sha256_transform(context, context->block);
    for (size_t i = 0; i < 8; ++i) {
        for (size_t j = 0; j < 4; ++j) {
            unsigned char byte =
                (unsigned char)(context->state[i] >> (24 - j * 8));
            hex[i * 8 + j * 2] = digits[byte >> 4];
            hex[i * 8 + j * 2 + 1] = digits[byte & 0x0f];
        }
    }
    hex[64] = '\0';
}

bool
jushell_revision_checksum(
    const jushell_tree *configuration,
    char checksum[65],
    jushell_result **result)
{
    char *json;
    size_t length = 0;
    jushell_revision_sha256 context;

    if (result != NULL) {
        *result = NULL;
    }
    if (configuration == NULL || checksum == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "configuration and checksum output are required");
        }
        return false;
    }
    json = jushell_tree_to_json(configuration, &length, result);
    if (json == NULL) {
        return false;
    }
    jushell_revision_sha256_init(&context);
    jushell_revision_sha256_update(
        &context, (const unsigned char *)json, length);
    jushell_revision_sha256_final(&context, checksum);
    free(json);
    return true;
}

static json_object *
jushell_revision_metadata_json(
    const void *metadata,
    size_t length,
    jushell_result **result)
{
    json_object *parsed;
    char *terminated;
    json_tokener *tokener;
    enum json_tokener_error parse_error;

    if (metadata == NULL && length == 0) {
        parsed = json_object_new_object();
        if (parsed == NULL && result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return parsed;
    }
    if (metadata == NULL || length > INT_MAX ||
        memchr(metadata, '\0', length) != NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "host metadata is malformed");
        }
        return NULL;
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    memcpy(terminated, metadata, length);
    terminated[length] = '\0';
    tokener = json_tokener_new();
    if (tokener == NULL) {
        free(terminated);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    parsed = json_tokener_parse_ex(tokener, terminated, (int)length);
    parse_error = json_tokener_get_error(tokener);
    if (parse_error != json_tokener_success ||
        json_tokener_get_parse_end(tokener) != length ||
        !jushell_revision_json_has_type(parsed, json_type_object)) {
        json_tokener_free(tokener);
        json_object_put(parsed);
        free(terminated);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "host metadata is not a JSON object");
        }
        return NULL;
    }
    json_tokener_free(tokener);
    free(terminated);
    return parsed;
}

char *
jushell_revision_document_create(
    const jushell_tree *configuration,
    uint64_t revision_id,
    uint64_t parent_id,
    const char *committed_at,
    const void *host_metadata,
    size_t host_metadata_length,
    size_t *length,
    jushell_result **result)
{
    char checksum[65];
    char *configuration_json;
    size_t configuration_length = 0;
    json_object *configuration_object = NULL;
    json_object *metadata = NULL;
    json_object *document = NULL;
    json_object *format_version = NULL;
    json_object *revision = NULL;
    json_object *id = NULL;
    json_object *parent = NULL;
    json_object *committed = NULL;
    json_object *checksum_json = NULL;
    const char *serialized;
    size_t serialized_length;
    char *copy = NULL;

    if (result != NULL) {
        *result = NULL;
    }
    if (length != NULL) {
        *length = 0;
    }
    if (configuration == NULL || revision_id == 0 ||
        parent_id >= revision_id || committed_at == NULL ||
        committed_at[0] == '\0' ||
        (host_metadata == NULL && host_metadata_length != 0)) {
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INVALID_VALUE,
                "revision document arguments are invalid");
        }
        return NULL;
    }
    if (!jushell_revision_checksum(
            configuration, checksum, result)) {
        return NULL;
    }
    configuration_json = jushell_tree_to_json(
        configuration, &configuration_length, result);
    if (configuration_json == NULL) {
        return NULL;
    }
    configuration_object = jushell_revision_parse_json(
        configuration_json,
        configuration_length,
        JUSHELL_STATUS_INTERNAL_ERROR,
        "configuration JSON could not be parsed",
        result);
    free(configuration_json);
    if (configuration_object == NULL) {
        return NULL;
    }
    metadata = jushell_revision_metadata_json(
        host_metadata, host_metadata_length, result);
    if (metadata == NULL) {
        json_object_put(configuration_object);
        return NULL;
    }
    document = json_object_new_object();
    format_version = json_object_new_int(1);
    revision = json_object_new_object();
    id = json_object_new_uint64(revision_id);
    parent = parent_id == 0
                 ? json_object_new_null()
                 : json_object_new_uint64(parent_id);
    committed = json_object_new_string(committed_at);
    checksum_json = json_object_new_string(checksum);
    if (document == NULL || format_version == NULL || revision == NULL ||
        id == NULL || committed == NULL || checksum_json == NULL ||
        (parent_id != 0 && parent == NULL)) {
        json_object_put(document);
        json_object_put(format_version);
        json_object_put(revision);
        json_object_put(id);
        json_object_put(parent);
        json_object_put(committed);
        json_object_put(checksum_json);
        json_object_put(metadata);
        json_object_put(configuration_object);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    json_object_object_add(revision, "id", id);
    json_object_object_add(revision, "parent_id", parent);
    json_object_object_add(revision, "committed_at", committed);
    json_object_object_add(revision, "checksum", checksum_json);
    json_object_object_add(revision, "metadata", metadata);
    json_object_object_add(document, "format_version", format_version);
    json_object_object_add(document, "revision", revision);
    json_object_object_add(document, "configuration", configuration_object);

    serialized = json_object_to_json_string_ext(
        document, JSON_C_TO_STRING_PLAIN);
    if (serialized == NULL) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "revision JSON formatting failed");
        }
        return NULL;
    }
    serialized_length = strlen(serialized);
    copy = malloc(serialized_length + 1);
    if (copy == NULL) {
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_revision_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    memcpy(copy, serialized, serialized_length + 1);
    json_object_put(document);
    if (length != NULL) {
        *length = serialized_length;
    }
    return copy;
}

void
jushell_revision_history_destroy(jushell_revision_history *history)
{
    if (history == NULL) {
        return;
    }
    for (size_t i = 0; i < history->count; ++i) {
        jushell_history_entry_destroy(&history->entries[i]);
    }
    free(history->entries);
    free(history);
}
#endif

#endif
