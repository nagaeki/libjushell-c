#ifndef JUSHELL_COMMIT_H
#define JUSHELL_COMMIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <jushell/revision.h>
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

/*
 * Return OK only after all external effects have completed. Return
 * JUSHELL_STATUS_RECOVERY_REQUIRED when external effects may have begun but
 * their outcome is unknown; the Pending Commit remains for Recovery. Any other
 * non-OK status asserts that no external effects occurred.
 */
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
 * A Pending Commit makes recovery required until it is resolved. The Pending
 * Commit and its configuration trees remain valid until recovery or close.
 */
JUSHELL_PUBLIC bool
jushell_commit_context_recovery_required(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC const jushell_pending_commit *
jushell_commit_context_pending(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC const char *
jushell_pending_commit_phase(
    const jushell_pending_commit *pending);

JUSHELL_PUBLIC uint64_t
jushell_pending_commit_prior_revision(
    const jushell_pending_commit *pending);

JUSHELL_PUBLIC uint64_t
jushell_pending_commit_proposed_revision(
    const jushell_pending_commit *pending);

JUSHELL_PUBLIC const jushell_tree *
jushell_pending_commit_prior_configuration(
    const jushell_pending_commit *pending);

JUSHELL_PUBLIC const jushell_tree *
jushell_pending_commit_proposed_configuration(
    const jushell_pending_commit *pending);

/*
 * Revision History is newest first and includes the current Revision.
 * Returned entries remain valid until the next mutation, recovery, or close.
 */
JUSHELL_PUBLIC size_t
jushell_commit_context_history_count(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC const jushell_revision_history *
jushell_commit_context_history(
    const jushell_commit_context *commit);

JUSHELL_PUBLIC const jushell_history_entry *
jushell_commit_context_history_entry(
    const jushell_commit_context *commit,
    size_t index);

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
 * Resolves a Pending Commit through the configured Recovery Callback. Recovery
 * is unavailable when no callback is configured or when the callback fails;
 * the Pending Commit continues to block normal operations in either case.
 */
JUSHELL_PUBLIC jushell_result *
jushell_commit_context_recover(jushell_commit_context *commit);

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
    jushell_recovery_fn recovery;
    void *recovery_context;
    char *host_metadata;
    size_t host_metadata_length;
    bool dirty;
    jushell_revision_history *history;
    jushell_pending_commit *pending;
};

struct jushell_pending_commit {
    char *phase;
    uint64_t prior_revision;
    uint64_t proposed_revision;
    jushell_tree *prior_configuration;
    jushell_tree *proposed_configuration;
    char *proposed_revision_document;
    size_t proposed_revision_document_length;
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

static json_object *
jushell_commit_parse_json_object(
    const char *bytes,
    size_t length,
    jushell_result **result);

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

static char *
jushell_commit_pending_json(
    json_object *revision_document,
    const jushell_tree *prior_configuration,
    const char *phase,
    size_t *length,
    jushell_result **result)
{
    json_object *document = json_object_new_object();
    json_object *format_version = json_object_new_int(1);
    json_object *phase_json = json_object_new_string(phase);
    json_object *proposed = NULL;
    json_object *proposed_configuration = NULL;
    json_object *prior_configuration_json = NULL;
    json_object *prior = NULL;
    json_object *configuration = NULL;
    char *prior_configuration_text = NULL;
    size_t prior_configuration_length = 0;
    char *copy;

    if (document == NULL || format_version == NULL || phase_json == NULL ||
        prior_configuration == NULL ||
        !json_object_object_get_ex(
            revision_document, "revision", &proposed) ||
        !jushell_commit_json_has_type(proposed, json_type_object) ||
        !json_object_object_get_ex(
            revision_document, "configuration", &configuration) ||
        !jushell_commit_json_has_type(configuration, json_type_object) ||
        !json_object_object_get_ex(
            proposed, "parent_id", &prior) ||
        (json_object_get_type(prior) != json_type_null &&
         !jushell_commit_json_has_type(prior, json_type_int))) {
        json_object_put(format_version);
        json_object_put(phase_json);
        json_object_put(document);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "proposed revision could not be read");
        }
        return NULL;
    }
    prior_configuration_text = jushell_tree_to_json(
        prior_configuration,
        &prior_configuration_length,
        result);
    if (prior_configuration_text == NULL) {
        json_object_put(format_version);
        json_object_put(phase_json);
        json_object_put(document);
        return NULL;
    }
    prior_configuration_json = jushell_commit_parse_json_object(
        prior_configuration_text,
        prior_configuration_length,
        result);
    free(prior_configuration_text);
    if (prior_configuration_json == NULL) {
        json_object_put(format_version);
        json_object_put(phase_json);
        json_object_put(document);
        return NULL;
    }
    proposed_configuration = json_object_get(configuration);
    json_object_object_add(document, "format_version", format_version);
    json_object_object_add(document, "phase", phase_json);
    json_object_object_add(
        document, "prior_revision", json_object_get(prior));
    json_object_object_add(
        document, "proposed_revision", json_object_get(proposed));
    json_object_object_add(
        document, "prior_configuration", prior_configuration_json);
    json_object_object_add(
        document, "proposed_configuration", proposed_configuration);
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
    char *configuration_json = NULL;
    size_t configuration_length = 0;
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
    configuration_json = jushell_tree_to_json(
        tree, &configuration_length, NULL);
    if (configuration_json == NULL) {
        error_message = "candidate configuration allocation failed";
        goto internal_error;
    }
    configuration = jushell_commit_parse_json_object(
        configuration_json,
        configuration_length,
        result);
    free(configuration_json);
    configuration_json = NULL;
    if (configuration == NULL) {
        json_object_put(envelope);
        return NULL;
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
    free(configuration_json);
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

static json_object *
jushell_commit_parse_json_object(
    const char *bytes,
    size_t length,
    jushell_result **result)
{
    char *terminated;
    json_tokener *tokener;
    json_object *parsed;
    enum json_tokener_error parse_error;

    if (bytes == NULL || length > INT_MAX ||
        memchr(bytes, '\0', length) != NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "state document is malformed");
        }
        return NULL;
    }
    terminated = malloc(length + 1);
    if (terminated == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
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

static void
jushell_commit_pending_destroy(jushell_pending_commit *pending)
{
    if (pending == NULL) {
        return;
    }
    free(pending->phase);
    jushell_tree_destroy(pending->prior_configuration);
    jushell_tree_destroy(pending->proposed_configuration);
    free(pending->proposed_revision_document);
    free(pending);
}

static jushell_tree *
jushell_commit_tree_from_json(
    const jushell_node_desc *schema,
    json_object *configuration,
    jushell_result **result)
{
    const char *text;

    if (!jushell_commit_json_has_type(
            configuration, json_type_object)) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending configuration is malformed");
        }
        return NULL;
    }
    text = json_object_to_json_string_ext(
        configuration, JSON_C_TO_STRING_PLAIN);
    if (text == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending configuration could not be serialized");
        }
        return NULL;
    }
    return jushell_tree_from_json(
        schema, text, strlen(text), result);
}

static bool
jushell_commit_pending_revision_valid(
    json_object *proposed,
    uint64_t prior_revision,
    uint64_t *proposed_revision,
    jushell_result **result)
{
    json_object *id = NULL;
    json_object *parent = NULL;
    json_object *checksum = NULL;
    int64_t proposed_value;

    if (!json_object_object_get_ex(proposed, "id", &id) ||
        !jushell_commit_json_has_type(id, json_type_int) ||
        !json_object_object_get_ex(proposed, "parent_id", &parent) ||
        !json_object_object_get_ex(proposed, "checksum", &checksum) ||
        !jushell_commit_json_has_type(checksum, json_type_string)) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending revision metadata is malformed");
        }
        return false;
    }
    proposed_value = json_object_get_int64(id);
    if (proposed_value <= 0) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending proposed revision is malformed");
        }
        return false;
    }
    if ((prior_revision == 0 &&
         json_object_get_type(parent) != json_type_null) ||
        (prior_revision != 0 &&
         (!jushell_commit_json_has_type(parent, json_type_int) ||
          json_object_get_uint64(parent) != prior_revision))) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending revision parent is malformed");
        }
        return false;
    }
    *proposed_revision = (uint64_t)proposed_value;
    return true;
}

static char *
jushell_commit_proposed_revision_document(
    json_object *proposed,
    json_object *configuration,
    size_t *length,
    jushell_result **result)
{
    json_object *document = json_object_new_object();
    json_object *format_version = json_object_new_int(1);
    char *copy;

    if (document == NULL || format_version == NULL) {
        json_object_put(document);
        json_object_put(format_version);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    json_object_object_add(
        document, "format_version", format_version);
    json_object_object_add(
        document, "revision", json_object_get(proposed));
    json_object_object_add(
        document, "configuration", json_object_get(configuration));
    copy = jushell_commit_document_copy(document, length, result);
    json_object_put(document);
    return copy;
}

static jushell_pending_commit *
jushell_commit_pending_from_json(
    jushell_commit_context *commit,
    json_object *document,
    jushell_result **result)
{
    json_object *format_version = NULL;
    json_object *phase = NULL;
    json_object *prior_revision_json = NULL;
    json_object *proposed = NULL;
    json_object *prior_configuration_json = NULL;
    json_object *proposed_configuration_json = NULL;
    json_object *legacy_configuration_json = NULL;
    json_object *checksum = NULL;
    const char *phase_text;
    size_t phase_length;
    uint64_t prior_revision = 0;
    uint64_t proposed_revision = 0;
    char calculated_checksum[65];
    jushell_pending_commit *pending = NULL;

    if (!json_object_object_get_ex(
            document, "format_version", &format_version) ||
        !jushell_commit_json_has_type(
            format_version, json_type_int) ||
        !json_object_object_get_ex(document, "phase", &phase) ||
        !json_object_object_get_ex(
            document, "prior_revision", &prior_revision_json) ||
        !json_object_object_get_ex(
            document, "proposed_revision", &proposed) ||
        !jushell_commit_json_has_type(proposed, json_type_object)) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending commit document is malformed");
        }
        return NULL;
    }
    (void)json_object_object_get_ex(
        document, "prior_configuration", &prior_configuration_json);
    (void)json_object_object_get_ex(
        document, "proposed_configuration", &proposed_configuration_json);
    (void)json_object_object_get_ex(
        document, "configuration", &legacy_configuration_json);
    if (prior_configuration_json != NULL &&
        proposed_configuration_json != NULL &&
        legacy_configuration_json == NULL) {
        /* Current pending-commit envelope. */
    } else if (prior_configuration_json == NULL &&
               proposed_configuration_json == NULL &&
               legacy_configuration_json != NULL) {
        proposed_configuration_json = legacy_configuration_json;
    } else {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending commit document is malformed");
        }
        return NULL;
    }
    if (json_object_get_int64(format_version) != 1) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_UNSUPPORTED_STATE_VERSION,
                "pending commit state version is unsupported");
        }
        return NULL;
    }
    if (!jushell_commit_json_has_type(phase, json_type_string)) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending commit phase is malformed");
        }
        return NULL;
    }
    phase_text = json_object_get_string(phase);
    phase_length = (size_t)json_object_get_string_len(phase);
    if (!((phase_length == 8 &&
           memcmp(phase_text, "prepared", 8) == 0) ||
          (phase_length == 7 &&
           memcmp(phase_text, "applied", 7) == 0) ||
          (phase_length == 9 &&
           memcmp(phase_text, "published", 9) == 0))) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending commit phase is invalid");
        }
        return NULL;
    }
    if (json_object_get_type(prior_revision_json) == json_type_null) {
        prior_revision = 0;
    } else if (jushell_commit_json_has_type(
                   prior_revision_json, json_type_int) &&
               json_object_get_int64(prior_revision_json) > 0) {
        prior_revision = json_object_get_uint64(prior_revision_json);
    } else {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending prior revision is malformed");
        }
        return NULL;
    }
    if (!jushell_commit_pending_revision_valid(
            proposed,
            prior_revision,
            &proposed_revision,
            result)) {
        return NULL;
    }

    pending = calloc(1, sizeof(*pending));
    if (pending == NULL) {
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    pending->phase = malloc(phase_length + 1);
    if (pending->phase == NULL) {
        jushell_commit_pending_destroy(pending);
        if (result != NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    memcpy(pending->phase, phase_text, phase_length);
    pending->phase[phase_length] = '\0';
    pending->prior_revision = prior_revision;
    pending->proposed_revision = proposed_revision;
    if (prior_configuration_json != NULL) {
        pending->prior_configuration = jushell_commit_tree_from_json(
            commit->schema, prior_configuration_json, result);
    } else if (prior_revision == commit->current_revision) {
        pending->prior_configuration =
            jushell_tree_copy(commit->committed, result);
    } else if (prior_revision == 0) {
        pending->prior_configuration =
            jushell_tree_create(commit->schema, result);
    } else {
        pending->prior_configuration = jushell_revision_load(
            commit->store,
            commit->schema,
            commit->committed,
            commit->current_revision,
            prior_revision,
            result);
    }
    pending->proposed_configuration = jushell_commit_tree_from_json(
        commit->schema, proposed_configuration_json, result);
    pending->proposed_revision_document =
        jushell_commit_proposed_revision_document(
            proposed,
            proposed_configuration_json,
            &pending->proposed_revision_document_length,
            result);
    if (pending->prior_configuration == NULL ||
        pending->proposed_configuration == NULL ||
        pending->proposed_revision_document == NULL) {
        jushell_commit_pending_destroy(pending);
        return NULL;
    }
    if (!json_object_object_get_ex(
            proposed, "checksum", &checksum) ||
        !jushell_revision_checksum(
            pending->proposed_configuration,
            calculated_checksum,
            result) ||
        strlen(json_object_get_string(checksum)) != 64 ||
        memcmp(
            json_object_get_string(checksum),
            calculated_checksum,
            64) != 0) {
        jushell_commit_pending_destroy(pending);
        if (result != NULL && *result == NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "pending proposed checksum is invalid");
        }
        return NULL;
    }
    return pending;
}

static bool
jushell_commit_load_pending(
    jushell_commit_context *commit,
    jushell_result **result)
{
    jushell_state_document *document;
    jushell_result *read_result = NULL;
    json_object *parsed = NULL;
    jushell_pending_commit *pending = NULL;
    const char *bytes;
    size_t length;

    document = jushell_state_store_read_document(
        commit->store, "pending.json", &read_result);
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
    parsed = jushell_commit_parse_json_object(
        bytes, length, result);
    jushell_state_document_destroy(document);
    if (parsed == NULL) {
        return false;
    }
    pending = jushell_commit_pending_from_json(commit, parsed, result);
    json_object_put(parsed);
    if (pending == NULL) {
        return false;
    }
    jushell_commit_pending_destroy(commit->pending);
    commit->pending = pending;
    return true;
}

static jushell_result *
jushell_commit_recovery_error(
    jushell_result *cause,
    const char *message)
{
    if (cause == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_RECOVERY_REQUIRED, message);
    }
    jushell_result_fail(
        cause, JUSHELL_STATUS_RECOVERY_REQUIRED, message);
    return cause;
}

static jushell_result *
jushell_commit_ensure_proposed_revision(
    jushell_commit_context *commit,
    const jushell_pending_commit *pending)
{
    jushell_state_document *existing;
    jushell_result *result = NULL;
    const char *bytes;
    size_t length;

    if (pending == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "pending commit is required");
    }
    existing = jushell_state_store_read_revision(
        commit->store, pending->proposed_revision, &result);
    if (existing == NULL) {
        if (jushell_result_status(result) !=
            JUSHELL_STATUS_REVISION_NOT_FOUND) {
            return result;
        }
        jushell_result_destroy(result);
        return jushell_state_store_write_revision(
            commit->store,
            pending->proposed_revision,
            pending->proposed_revision_document,
            pending->proposed_revision_document_length);
    }
    bytes = jushell_state_document_bytes(existing, &length);
    if (length != pending->proposed_revision_document_length ||
        memcmp(
            bytes,
            pending->proposed_revision_document,
            length) != 0) {
        jushell_state_document_destroy(existing);
        jushell_result_destroy(result);
        return jushell_commit_error(
            JUSHELL_STATUS_STATE_CORRUPT,
            "proposed revision conflicts with published state");
    }
    jushell_state_document_destroy(existing);
    jushell_result_destroy(result);
    return jushell_commit_error(
        JUSHELL_STATUS_OK, "proposed revision is published");
}

static jushell_result *
jushell_commit_publish_proposed_current(
    jushell_commit_context *commit,
    const jushell_pending_commit *pending)
{
    return jushell_state_store_write_document(
        commit->store,
        "current.json",
        pending->proposed_revision_document,
        pending->proposed_revision_document_length);
}

static jushell_result *
jushell_commit_restore_prior_current(
    jushell_commit_context *commit,
    const jushell_pending_commit *pending)
{
    jushell_state_document *prior;
    jushell_result *result;
    const char *bytes;
    size_t length;

    if (pending->prior_revision == 0) {
        return jushell_state_store_remove_document(
            commit->store, "current.json");
    }
    prior = jushell_state_store_read_revision(
        commit->store, pending->prior_revision, &result);
    if (prior == NULL) {
        return result;
    }
    bytes = jushell_state_document_bytes(prior, &length);
    result = jushell_state_store_write_document(
        commit->store, "current.json", bytes, length);
    jushell_state_document_destroy(prior);
    return result;
}

static bool
jushell_commit_trees_equal(
    const jushell_tree *left,
    const jushell_tree *right)
{
    jushell_result *left_result = NULL;
    jushell_result *right_result = NULL;
    size_t left_length = 0;
    size_t right_length = 0;
    char *left_text = jushell_tree_to_json(
        left, &left_length, &left_result);
    char *right_text = jushell_tree_to_json(
        right, &right_length, &right_result);
    bool equal;

    if (left_text == NULL || right_text == NULL) {
        jushell_result_destroy(left_result);
        jushell_result_destroy(right_result);
        free(left_text);
        free(right_text);
        return false;
    }
    jushell_result_destroy(left_result);
    jushell_result_destroy(right_result);
    equal = left_length == right_length &&
            memcmp(left_text, right_text, left_length) == 0;
    free(left_text);
    free(right_text);
    return equal;
}

static bool
jushell_commit_load_history(
    jushell_commit_context *commit,
    jushell_result **result)
{
    jushell_revision_history *history = jushell_revision_history_load(
        commit->store, commit->current_revision, result);

    if (history == NULL) {
        return false;
    }
    jushell_revision_history_destroy(commit->history);
    commit->history = history;
    return true;
}

static jushell_result *
jushell_commit_prune_history(jushell_commit_context *commit)
{
    return jushell_revision_history_prune(
        commit->history, commit->store, commit->retention_limit);
}

static jushell_tree *
jushell_commit_load_revision_tree(
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result **result)
{
    return jushell_revision_load(
        commit->store,
        commit->schema,
        commit->committed,
        commit->current_revision,
        revision_id,
        result);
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
    jushell_result *exists_result = NULL;
    jushell_tree *committed = NULL;
    uint64_t revision_id = 0;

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
    committed = jushell_revision_load_current(
        commit->store, commit->schema, &revision_id, result);
    if (committed == NULL) {
        return false;
    }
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
    json_object *envelope = NULL;
    json_object *configuration = NULL;
    json_object *format_version = NULL;
    json_object *base_revision = NULL;
    jushell_result *read_result = NULL;
    jushell_result *exists_result = NULL;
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
    envelope = jushell_commit_parse_json_object(
        bytes, length, result);
    jushell_state_document_destroy(document);
    if (envelope == NULL ||
        !json_object_object_get_ex(
            envelope, "format_version", &format_version) ||
        !jushell_commit_json_has_type(format_version, json_type_int) ||
        !json_object_object_get_ex(
            envelope, "base_revision", &base_revision) ||
        !json_object_object_get_ex(
            envelope, "configuration", &configuration) ||
        !jushell_commit_json_has_type(
            configuration, json_type_object)) {
        json_object_put(envelope);
        if (result != NULL && *result == NULL) {
            *result = jushell_commit_error(
                JUSHELL_STATUS_STATE_CORRUPT,
                "candidate document is malformed");
        }
        return false;
    }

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

    {
        const char *configuration_text =
            json_object_to_json_string_ext(
                configuration, JSON_C_TO_STRING_PLAIN);
        if (configuration_text == NULL) {
            json_object_put(envelope);
            if (result != NULL) {
                *result = jushell_commit_error(
                    JUSHELL_STATUS_STATE_CORRUPT,
                    "candidate configuration could not be serialized");
            }
            return false;
        }
        candidate = jushell_tree_from_json(
            commit->schema,
            configuration_text,
            strlen(configuration_text),
            result);
    }
    if (candidate == NULL) {
        jushell_tree_destroy(candidate);
        json_object_put(envelope);
        return false;
    }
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
    jushell_result *load_result = NULL;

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
    commit->recovery = config->recovery;
    commit->recovery_context = config->recovery_context;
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
    if (!jushell_commit_load_current(commit, &load_result)) {
        if (result != NULL) {
            *result = load_result;
        } else {
            jushell_result_destroy(load_result);
        }
        jushell_commit_context_close(commit);
        return NULL;
    }
    jushell_result_destroy(load_result);
    load_result = NULL;
    if (!jushell_commit_load_candidate(commit, &load_result)) {
        if (result != NULL) {
            *result = load_result;
        } else {
            jushell_result_destroy(load_result);
        }
        jushell_commit_context_close(commit);
        return NULL;
    }
    jushell_result_destroy(load_result);
    load_result = NULL;
    if (!jushell_commit_load_history(commit, &load_result)) {
        if (result != NULL) {
            *result = load_result;
        } else {
            jushell_result_destroy(load_result);
        }
        jushell_commit_context_close(commit);
        return NULL;
    }
    jushell_result_destroy(load_result);
    load_result = NULL;
    {
        jushell_result *exists_result = NULL;

        if (jushell_state_store_document_exists(
                commit->store, "pending.json", &exists_result)) {
            jushell_result_destroy(exists_result);
            if (!jushell_commit_load_pending(commit, &load_result)) {
                if (result != NULL) {
                    *result = load_result;
                } else {
                    jushell_result_destroy(load_result);
                }
                jushell_commit_context_close(commit);
                return NULL;
            }
            jushell_result_destroy(load_result);
        } else if (jushell_result_status(exists_result) !=
                   JUSHELL_STATUS_OK) {
            if (result != NULL) {
                *result = exists_result;
            } else {
                jushell_result_destroy(exists_result);
            }
            jushell_commit_context_close(commit);
            return NULL;
        } else {
            jushell_result_destroy(exists_result);
        }
    }
    if (result != NULL) {
        *result = jushell_commit_error(
            JUSHELL_STATUS_OK, "commit context opened");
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

bool
jushell_commit_context_recovery_required(
    const jushell_commit_context *commit)
{
    jushell_result *result = NULL;
    bool exists;

    if (commit == NULL) {
        return false;
    }
    if (commit->pending != NULL) {
        return true;
    }
    exists = jushell_state_store_document_exists(
        commit->store, "pending.json", &result);
    if (!exists &&
        jushell_result_status(result) != JUSHELL_STATUS_OK) {
        exists = true;
    }
    jushell_result_destroy(result);
    return exists;
}

const jushell_pending_commit *
jushell_commit_context_pending(
    const jushell_commit_context *commit)
{
    return commit == NULL ? NULL : commit->pending;
}

const char *
jushell_pending_commit_phase(
    const jushell_pending_commit *pending)
{
    return pending == NULL ? NULL : pending->phase;
}

uint64_t
jushell_pending_commit_prior_revision(
    const jushell_pending_commit *pending)
{
    return pending == NULL ? 0 : pending->prior_revision;
}

uint64_t
jushell_pending_commit_proposed_revision(
    const jushell_pending_commit *pending)
{
    return pending == NULL ? 0 : pending->proposed_revision;
}

const jushell_tree *
jushell_pending_commit_prior_configuration(
    const jushell_pending_commit *pending)
{
    return pending == NULL ? NULL : pending->prior_configuration;
}

const jushell_tree *
jushell_pending_commit_proposed_configuration(
    const jushell_pending_commit *pending)
{
    return pending == NULL ? NULL : pending->proposed_configuration;
}

size_t
jushell_commit_context_history_count(
    const jushell_commit_context *commit)
{
    return commit == NULL
               ? 0
               : jushell_revision_history_count(commit->history);
}

const jushell_revision_history *
jushell_commit_context_history(
    const jushell_commit_context *commit)
{
    return commit == NULL ? NULL : commit->history;
}

const jushell_history_entry *
jushell_commit_context_history_entry(
    const jushell_commit_context *commit,
    size_t index)
{
    return commit == NULL
               ? NULL
               : jushell_revision_history_entry(commit->history, index);
}

static jushell_result *
jushell_commit_mutation_guard(const jushell_commit_context *commit)
{
    jushell_result *pending_result = NULL;

    if (commit->pending != NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "pending commit must be recovered before mutation");
    }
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
    if (callback_status == JUSHELL_STATUS_RECOVERY_REQUIRED) {
        jushell_result_fail(
            callback_result,
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "consumer apply may have external effects");
        return callback_result;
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
    jushell_result *operation_result = NULL;
    jushell_result *cleanup_result = NULL;
    jushell_result *pending_result = NULL;
    json_object *revision_document_json = NULL;
    jushell_tree *committed_snapshot = NULL;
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
    if (!jushell_commit_timestamp(committed_at)) {
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR,
            "commit timestamp could not be created");
    }
    revision_document = jushell_revision_document_create(
        commit->candidate,
        revision_id,
        parent_id,
        committed_at,
        commit->host_metadata,
        commit->host_metadata_length,
        &revision_length,
        &operation_result);
    if (revision_document == NULL) {
        return operation_result;
    }
    revision_document_json = jushell_commit_parse_json_object(
        revision_document, revision_length, &operation_result);
    if (revision_document_json == NULL) {
        free(revision_document);
        return operation_result;
    }
    committed_snapshot = jushell_tree_copy(commit->candidate, NULL);
    if (committed_snapshot == NULL) {
        json_object_put(revision_document_json);
        free(revision_document);
        return jushell_commit_error(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }

    pending_document = jushell_commit_pending_json(
        revision_document_json,
        commit->committed,
        "prepared",
        &pending_length,
        &operation_result);
    if (pending_document == NULL) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        free(revision_document);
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
        json_object_put(revision_document_json);
        free(revision_document);
        return operation_result;
    }
    jushell_result_destroy(operation_result);
    operation_result = NULL;
    if (!jushell_commit_load_pending(commit, &operation_result)) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        free(revision_document);
        return jushell_commit_recovery_error(
            operation_result, "prepared commit could not be loaded");
    }
    jushell_result_destroy(operation_result);
    operation_result = NULL;

    operation_result = jushell_commit_run_apply(commit);
    if (operation_result != NULL) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        free(revision_document);
        if (jushell_result_status(operation_result) ==
            JUSHELL_STATUS_RECOVERY_REQUIRED) {
            return operation_result;
        }
        cleanup_result = jushell_state_store_remove_document(
            commit->store, "pending.json");
        if (jushell_result_status(cleanup_result) != JUSHELL_STATUS_OK) {
            jushell_result_destroy(operation_result);
            jushell_result_fail(
                cleanup_result,
                JUSHELL_STATUS_RECOVERY_REQUIRED,
                "apply failed and pending commit cleanup failed");
            return cleanup_result;
        }
        jushell_result_destroy(cleanup_result);
        jushell_commit_pending_destroy(commit->pending);
        commit->pending = NULL;
        return operation_result;
    }

    pending_document = jushell_commit_pending_json(
        revision_document_json,
        commit->committed,
        "applied",
        &pending_length,
        &operation_result);
    if (pending_document == NULL) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        free(revision_document);
        return jushell_commit_recovery_error(
            operation_result,
            "applied phase could not be prepared after apply");
    }
    operation_result = jushell_state_store_write_document(
        commit->store,
        "pending.json",
        pending_document,
        pending_length);
    free(pending_document);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        free(revision_document);
        return jushell_commit_recovery_error(
            operation_result,
            "apply completed but its phase could not be journaled");
    }
    jushell_result_destroy(operation_result);
    operation_result = NULL;
    if (!jushell_commit_load_pending(commit, &operation_result)) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        free(revision_document);
        return jushell_commit_recovery_error(
            operation_result, "applied commit could not be loaded");
    }
    jushell_result_destroy(operation_result);
    operation_result = NULL;
    operation_result = jushell_state_store_write_revision(
        commit->store,
        revision_id,
        revision_document,
        revision_length);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        free(revision_document);
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        return jushell_commit_recovery_error(
            operation_result,
            "revision publication failed after apply");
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
        json_object_put(revision_document_json);
        return jushell_commit_recovery_error(
            operation_result,
            "current publication failed after apply");
    }
    jushell_result_destroy(operation_result);

    operation_result = jushell_state_store_remove_document(
        commit->store, "candidate.json");
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_tree_destroy(committed_snapshot);
        json_object_put(revision_document_json);
        return jushell_commit_recovery_error(
            operation_result,
            "candidate clearing failed after publication");
    }
    jushell_result_destroy(operation_result);
    jushell_tree_destroy(commit->committed);
    commit->committed = committed_snapshot;
    commit->current_revision = revision_id;
    commit->candidate_base_revision = revision_id;
    commit->dirty = false;

    pending_document = jushell_commit_pending_json(
        revision_document_json,
        commit->pending == NULL
            ? commit->committed
            : commit->pending->prior_configuration,
        "published",
        &pending_length,
        &operation_result);
    if (pending_document == NULL) {
        json_object_put(revision_document_json);
        return jushell_commit_recovery_error(
            operation_result,
            "published phase could not be prepared");
    }
    operation_result = jushell_state_store_write_document(
        commit->store,
        "pending.json",
        pending_document,
        pending_length);
    free(pending_document);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        json_object_put(revision_document_json);
        return jushell_commit_recovery_error(
            operation_result,
            "publication phase could not be journaled");
    }
    jushell_result_destroy(operation_result);
    operation_result = NULL;
    if (!jushell_commit_load_pending(commit, &operation_result)) {
        json_object_put(revision_document_json);
        return jushell_commit_recovery_error(
            operation_result, "published commit could not be loaded");
    }
    jushell_result_destroy(operation_result);
    operation_result = NULL;

    operation_result = jushell_commit_run_finalize(commit, revision_id);
    if (operation_result != NULL) {
        if (jushell_result_status(operation_result) !=
            JUSHELL_STATUS_RECOVERY_REQUIRED) {
            jushell_result_fail(
                operation_result,
                JUSHELL_STATUS_RECOVERY_REQUIRED,
                jushell_result_message(operation_result));
        }
        json_object_put(revision_document_json);
        return operation_result;
    }
    cleanup_result = jushell_state_store_remove_document(
        commit->store, "pending.json");
    if (jushell_result_status(cleanup_result) != JUSHELL_STATUS_OK) {
        json_object_put(revision_document_json);
        jushell_result_fail(
            cleanup_result,
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "published commit cleanup failed");
        return cleanup_result;
    }
    jushell_result_destroy(cleanup_result);
    jushell_commit_pending_destroy(commit->pending);
    commit->pending = NULL;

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
        json_object_put(revision_document_json);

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
    if (relative >= jushell_revision_history_count(commit->history)) {
        return jushell_commit_error(
            JUSHELL_STATUS_REVISION_NOT_FOUND,
            "rollback revision was not found");
    }
    revision_id = jushell_history_entry_revision_id(
        jushell_revision_history_entry(commit->history, relative));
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
    retained = jushell_revision_history_contains(
        commit->history, revision_id);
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
jushell_commit_context_recover(jushell_commit_context *commit)
{
    jushell_recovery_decision decision = 0;
    jushell_result *callback_result;
    jushell_status callback_status;
    jushell_result *operation_result = NULL;
    jushell_tree *new_candidate = NULL;
    jushell_tree *new_committed = NULL;
    jushell_revision_history *new_history = NULL;
    uint64_t new_revision;

    if (commit == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_INVALID_VALUE,
            "commit context is required");
    }
    if (commit->pending == NULL) {
        jushell_result *exists_result = NULL;
        bool exists = jushell_state_store_document_exists(
            commit->store, "pending.json", &exists_result);

        if (!exists &&
            jushell_result_status(exists_result) == JUSHELL_STATUS_OK) {
            jushell_result_destroy(exists_result);
            return jushell_commit_error(
                JUSHELL_STATUS_NO_CHANGES,
                "no pending commit requires recovery");
        }
        if (!exists) {
            return exists_result;
        }
        jushell_result_destroy(exists_result);
        if (!jushell_commit_load_pending(commit, &operation_result)) {
            return operation_result;
        }
        jushell_result_destroy(operation_result);
        operation_result = NULL;
    }
    if (commit->recovery == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "no recovery callback is configured");
    }
    callback_result = jushell_result_create(JUSHELL_STATUS_OK, NULL);
    if (callback_result == NULL) {
        return jushell_commit_error(
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "recovery callback result could not be created");
    }
    callback_status = commit->recovery(
        commit->recovery_context,
        commit,
        commit->pending,
        &decision,
        callback_result);
    if (callback_status != JUSHELL_STATUS_OK ||
        jushell_result_status(callback_result) != JUSHELL_STATUS_OK) {
        if (jushell_result_status(callback_result) == JUSHELL_STATUS_OK) {
            jushell_result_fail(
                callback_result,
                JUSHELL_STATUS_RECOVERY_REQUIRED,
                "recovery callback failed");
        } else {
            jushell_result_fail(
                callback_result,
                JUSHELL_STATUS_RECOVERY_REQUIRED,
                jushell_result_message(callback_result));
        }
        return callback_result;
    }
    if (decision != JUSHELL_RECOVERY_ACCEPT_NEW &&
        decision != JUSHELL_RECOVERY_RESTORE_PRIOR) {
        jushell_result_fail(
            callback_result,
            JUSHELL_STATUS_RECOVERY_REQUIRED,
            "recovery callback returned an invalid decision");
        return callback_result;
    }
    jushell_result_destroy(callback_result);

    if (decision == JUSHELL_RECOVERY_ACCEPT_NEW) {
        new_candidate = jushell_tree_copy(
            commit->pending->proposed_configuration, NULL);
        new_committed = jushell_tree_copy(
            commit->pending->proposed_configuration, NULL);
        new_revision = commit->pending->proposed_revision;
        if (new_candidate == NULL || new_committed == NULL) {
            operation_result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            goto recovery_failed;
        }
        operation_result = jushell_commit_ensure_proposed_revision(
            commit, commit->pending);
        if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
            goto recovery_failed;
        }
        jushell_result_destroy(operation_result);
        operation_result = jushell_commit_publish_proposed_current(
            commit, commit->pending);
        if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
            goto recovery_failed;
        }
        jushell_result_destroy(operation_result);
        operation_result = jushell_state_store_remove_document(
            commit->store, "candidate.json");
        if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
            goto recovery_failed;
        }
        jushell_result_destroy(operation_result);
    } else {
        new_candidate = jushell_tree_copy(
            commit->pending->prior_configuration, NULL);
        new_committed = jushell_tree_copy(
            commit->pending->prior_configuration, NULL);
        new_revision = commit->pending->prior_revision;
        if (new_candidate == NULL || new_committed == NULL) {
            operation_result = jushell_commit_error(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
            goto recovery_failed;
        }
        operation_result = jushell_commit_restore_prior_current(
            commit, commit->pending);
        if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
            goto recovery_failed;
        }
        jushell_result_destroy(operation_result);
        operation_result = jushell_state_store_remove_document(
            commit->store, "candidate.json");
        if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
            goto recovery_failed;
        }
        jushell_result_destroy(operation_result);
        operation_result = jushell_state_store_remove_revision(
            commit->store, commit->pending->proposed_revision);
        if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
            goto recovery_failed;
        }
        jushell_result_destroy(operation_result);
    }

    new_history = jushell_revision_history_load(
        commit->store, new_revision, &operation_result);
    if (new_history == NULL) {
        goto recovery_failed;
    }
    jushell_result_destroy(operation_result);
    operation_result = jushell_state_store_remove_document(
        commit->store, "pending.json");
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_revision_history_destroy(new_history);
        new_history = NULL;
        goto recovery_failed;
    }
    jushell_result_destroy(operation_result);
    operation_result = NULL;

    jushell_tree_destroy(commit->candidate);
    jushell_tree_destroy(commit->committed);
    jushell_revision_history_destroy(commit->history);
    jushell_commit_pending_destroy(commit->pending);
    commit->candidate = new_candidate;
    commit->committed = new_committed;
    commit->history = new_history;
    commit->pending = NULL;
    commit->current_revision = new_revision;
    commit->candidate_base_revision = new_revision;
    commit->dirty = false;
    operation_result =
        jushell_state_store_cleanup_temporary_files(commit->store);
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_result_destroy(operation_result);
        operation_result = jushell_commit_error(
            JUSHELL_STATUS_OK, "pending commit recovered");
        (void)jushell_result_add_warning(
            operation_result, "temporary state cleanup failed");
    } else {
        jushell_result_destroy(operation_result);
        operation_result = jushell_commit_error(
            JUSHELL_STATUS_OK, "pending commit recovered");
    }
    return operation_result;

recovery_failed:
    jushell_tree_destroy(new_candidate);
    jushell_tree_destroy(new_committed);
    jushell_revision_history_destroy(new_history);
    return jushell_commit_recovery_error(
        operation_result, "pending commit recovery could not complete");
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
    jushell_revision_history_destroy(commit->history);
    jushell_commit_pending_destroy(commit->pending);
    free(commit->host_metadata);
    free(commit);
}
#endif

#endif
