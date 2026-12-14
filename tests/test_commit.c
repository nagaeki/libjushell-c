#include <jushell/commit.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures;

#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__,        \
                    __LINE__, #condition);                                 \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static const jushell_node_desc empty_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static unsigned string_node_validations;

static jushell_status
observe_string_node(
    void *context,
    const jushell_path *path,
    const jushell_value *previous,
    const jushell_value *proposed,
    jushell_result *result)
{
    (void)context;
    (void)path;
    (void)previous;
    (void)proposed;
    (void)result;
    ++string_node_validations;
    return JUSHELL_STATUS_OK;
}

static const jushell_node_desc string_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "description",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_STRING,
        NULL,
        0,
        observe_string_node,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc string_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    string_children,
    sizeof(string_children) / sizeof(string_children[0]),
    NULL,
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static const jushell_node_desc required_child = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "name",
    JUSHELL_NODE_LEAF,
    true,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    JUSHELL_LEAF_STRING,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static const jushell_node_desc required_container_children[] = {
    required_child,
};

static const jushell_node_desc required_container = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "profile",
    JUSHELL_NODE_OBJECT,
    false,
    required_container_children,
    sizeof(required_container_children) /
        sizeof(required_container_children[0]),
    NULL,
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static const jushell_node_desc required_root_children[] = {
    required_container,
};

static const jushell_node_desc required_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    required_root_children,
    sizeof(required_root_children) / sizeof(required_root_children[0]),
    NULL,
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

struct commit_observation {
    const char *state_directory;
    unsigned apply_calls;
    unsigned candidate_validation_calls;
    unsigned finalize_calls;
    unsigned recovery_calls;
    bool apply_candidate_is_snapshot;
    bool apply_committed_is_snapshot;
    bool apply_saw_candidate_value;
    bool apply_saw_committed_as_empty;
    bool apply_saw_unpublished_state;
    bool apply_saw_prepared_pending;
    bool apply_recorded_external_effect;
    unsigned ambiguous_apply_on_call;
    bool finalize_saw_published_state;
    bool fail_finalize;
    bool recovery_saw_prior_empty;
    bool recovery_saw_proposed_value;
    uint64_t finalized_revision;
    uint64_t recovery_prior_revision;
    uint64_t recovery_proposed_revision;
    jushell_recovery_decision recovery_decision;
};

static bool
path_exists(const char *path);

static jushell_status
reject_whole_candidate(
    void *context,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result)
{
    struct commit_observation *observation = context;

    (void)candidate;
    (void)committed;
    ++observation->candidate_validation_calls;
    jushell_result_fail(
        result,
        JUSHELL_STATUS_VALIDATION_FAILED,
        "whole candidate rejected");
    return JUSHELL_STATUS_VALIDATION_FAILED;
}

static jushell_status
observe_apply(
    void *context,
    jushell_commit_context *commit,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result)
{
    struct commit_observation *observation = context;

    (void)commit;
    (void)candidate;
    (void)committed;
    (void)result;
    ++observation->apply_calls;
    return JUSHELL_STATUS_OK;
}

static jushell_status
failing_apply(
    void *context,
    jushell_commit_context *commit,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result)
{
    struct commit_observation *observation = context;
    jushell_path *description;
    jushell_result *query_result = NULL;
    const jushell_value *candidate_value;
    char pending_path[1024];

    observation->apply_candidate_is_snapshot =
        candidate != jushell_commit_context_candidate(commit);
    observation->apply_committed_is_snapshot =
        committed != jushell_commit_context_committed(commit);
    description = jushell_path_create(
        "/description", strlen("/description"), NULL);
    candidate_value = jushell_tree_get(candidate, description, &query_result);
    observation->apply_saw_candidate_value =
        candidate_value != NULL &&
        strcmp(jushell_value_as_string(candidate_value, NULL), "applied") == 0;
    observation->apply_saw_committed_as_empty =
        !jushell_tree_contains(committed, description);
    (void)snprintf(
        pending_path,
        sizeof(pending_path),
        "%s/pending.json",
        observation->state_directory);
    observation->apply_saw_prepared_pending = path_exists(pending_path);
    jushell_result_destroy(query_result);
    jushell_path_destroy(description);
    ++observation->apply_calls;
    jushell_result_fail(
        result, JUSHELL_STATUS_INVALID_VALUE, "consumer apply failed");
    return JUSHELL_STATUS_INVALID_VALUE;
}

static jushell_status
ambiguous_apply(
    void *context,
    jushell_commit_context *commit,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result)
{
    struct commit_observation *observation = context;

    (void)commit;
    (void)candidate;
    (void)committed;
    ++observation->apply_calls;
    if (observation->apply_calls != observation->ambiguous_apply_on_call) {
        return JUSHELL_STATUS_OK;
    }
    observation->apply_recorded_external_effect = true;
    jushell_result_fail(
        result,
        JUSHELL_STATUS_IO_ERROR,
        "consumer apply outcome is ambiguous");
    return JUSHELL_STATUS_RECOVERY_REQUIRED;
}

static jushell_status
successful_apply(
    void *context,
    jushell_commit_context *commit,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result)
{
    struct commit_observation *observation = context;
    jushell_path *description = jushell_path_create(
        "/description", strlen("/description"), NULL);
    const jushell_value *candidate_value =
        jushell_tree_get(candidate, description, NULL);
    char current_path[1024];
    char pending_path[1024];
    char revision_path[1024];

    (void)result;
    (void)snprintf(
        current_path,
        sizeof(current_path),
        "%s/current.json",
        observation->state_directory);
    (void)snprintf(
        pending_path,
        sizeof(pending_path),
        "%s/pending.json",
        observation->state_directory);
    (void)snprintf(
        revision_path,
        sizeof(revision_path),
        "%s/revisions/00000000000000000001.json",
        observation->state_directory);
    observation->apply_saw_candidate_value =
        candidate_value != NULL &&
        strcmp(jushell_value_as_string(candidate_value, NULL), "edge") == 0;
    observation->apply_saw_committed_as_empty =
        !jushell_tree_contains(committed, description);
    observation->apply_saw_unpublished_state =
        jushell_commit_context_current_revision(commit) == 0 &&
        jushell_commit_context_is_dirty(commit) &&
        !path_exists(current_path) &&
        !path_exists(revision_path);
    observation->apply_saw_prepared_pending = path_exists(pending_path);
    jushell_path_destroy(description);
    ++observation->apply_calls;
    return JUSHELL_STATUS_OK;
}

static jushell_status
inspect_finalize(
    void *context,
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result *result)
{
    struct commit_observation *observation = context;
    jushell_path *description = jushell_path_create(
        "/description", strlen("/description"), NULL);
    char current_path[1024];
    char revision_path[1024];

    (void)result;
    (void)snprintf(
        current_path,
        sizeof(current_path),
        "%s/current.json",
        observation->state_directory);
    (void)snprintf(
        revision_path,
        sizeof(revision_path),
        "%s/revisions/00000000000000000001.json",
        observation->state_directory);
    observation->finalize_saw_published_state =
        jushell_commit_context_current_revision(commit) == 1 &&
        !jushell_commit_context_is_dirty(commit) &&
        jushell_tree_contains(
            jushell_commit_context_committed(commit), description) &&
        path_exists(current_path) &&
        path_exists(revision_path);
    observation->finalized_revision = revision_id;
    ++observation->finalize_calls;
    jushell_path_destroy(description);
    return JUSHELL_STATUS_OK;
}

static jushell_status
observe_finalize(
    void *context,
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result *result)
{
    struct commit_observation *observation = context;

    (void)commit;
    (void)revision_id;
    (void)result;
    ++observation->finalize_calls;
    return JUSHELL_STATUS_OK;
}

static jushell_status
failing_finalize(
    void *context,
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result *result)
{
    struct commit_observation *observation = context;

    (void)commit;
    (void)revision_id;
    ++observation->finalize_calls;
    if (!observation->fail_finalize) {
        return JUSHELL_STATUS_OK;
    }
    jushell_result_fail(
        result,
        JUSHELL_STATUS_INVALID_VALUE,
        "finalize notification failed");
    return JUSHELL_STATUS_INVALID_VALUE;
}

static jushell_status
recover_commit(
    void *context,
    jushell_commit_context *commit,
    const jushell_pending_commit *pending,
    jushell_recovery_decision *decision,
    jushell_result *result)
{
    struct commit_observation *observation = context;
    jushell_path *description = jushell_path_create(
        "/description", strlen("/description"), NULL);
    const jushell_tree *prior =
        jushell_pending_commit_prior_configuration(pending);
    const jushell_tree *proposed =
        jushell_pending_commit_proposed_configuration(pending);
    const jushell_value *proposed_value =
        jushell_tree_get(proposed, description, NULL);

    (void)commit;
    (void)result;
    ++observation->recovery_calls;
    observation->recovery_prior_revision =
        jushell_pending_commit_prior_revision(pending);
    observation->recovery_proposed_revision =
        jushell_pending_commit_proposed_revision(pending);
    observation->recovery_saw_prior_empty =
        !jushell_tree_contains(prior, description);
    observation->recovery_saw_proposed_value =
        proposed_value != NULL &&
        strcmp(jushell_value_as_string(proposed_value, NULL), "edge") == 0;
    *decision = observation->recovery_decision;
    jushell_path_destroy(description);
    return JUSHELL_STATUS_OK;
}

static jushell_status
failing_recover(
    void *context,
    jushell_commit_context *commit,
    const jushell_pending_commit *pending,
    jushell_recovery_decision *decision,
    jushell_result *result)
{
    struct commit_observation *observation = context;

    (void)commit;
    (void)pending;
    (void)decision;
    ++observation->recovery_calls;
    jushell_result_fail(
        result,
        JUSHELL_STATUS_INVALID_VALUE,
        "consumer recovery failed");
    return JUSHELL_STATUS_INVALID_VALUE;
}

static jushell_status
positive_uint(
    void *context,
    const jushell_path *path,
    const jushell_value *previous,
    const jushell_value *proposed,
    jushell_result *result)
{
    (void)context;
    (void)path;
    (void)previous;
    if (proposed != NULL && jushell_value_as_uint64(proposed) == 0) {
        jushell_result_fail(
            result, JUSHELL_STATUS_VALIDATION_FAILED, "MTU must be positive");
        return JUSHELL_STATUS_VALIDATION_FAILED;
    }
    return JUSHELL_STATUS_OK;
}

static jushell_status
reject_bad_map_key(
    void *context,
    const char *key,
    size_t key_length,
    jushell_result *result)
{
    (void)context;
    if (key_length == 3 && memcmp(key, "bad", 3) == 0) {
        jushell_result_fail(
            result, JUSHELL_STATUS_INVALID_VALUE, "map key rejected");
        return JUSHELL_STATUS_INVALID_VALUE;
    }
    return JUSHELL_STATUS_OK;
}

static jushell_status
reject_reserved_interface_name(
    void *context,
    const jushell_path *path,
    const jushell_value *previous,
    const jushell_value *proposed,
    jushell_result *result)
{
    const char *name;

    (void)context;
    (void)path;
    (void)previous;
    name = jushell_value_as_string(proposed, NULL);
    if (name != NULL && strcmp(name, "_reserved") == 0) {
        jushell_result_fail(
            result,
            JUSHELL_STATUS_VALIDATION_FAILED,
            "interface name rejected");
        return JUSHELL_STATUS_VALIDATION_FAILED;
    }
    return JUSHELL_STATUS_OK;
}

static const char *const mode_values[] = {"inet", "inet6"};

static const jushell_node_desc editable_interface_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "name",
        JUSHELL_NODE_LEAF,
        true,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_STRING,
        NULL,
        0,
        reject_reserved_interface_name,
        NULL,
        NULL,
        NULL,
    },
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "mtu",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_UINT64,
        NULL,
        0,
        positive_uint,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc editable_interface_item = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "interface",
    JUSHELL_NODE_OBJECT,
    false,
    editable_interface_children,
    sizeof(editable_interface_children) /
        sizeof(editable_interface_children[0]),
    NULL,
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static const jushell_node_desc editable_server_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "port",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_UINT64,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc editable_server_item = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "server",
    JUSHELL_NODE_OBJECT,
    false,
    editable_server_children,
    sizeof(editable_server_children) /
        sizeof(editable_server_children[0]),
    NULL,
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static const jushell_node_desc editable_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "interfaces",
        JUSHELL_NODE_LIST,
        false,
        NULL,
        0,
        NULL,
        &editable_interface_item,
        "name",
        0,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "servers",
        JUSHELL_NODE_MAP,
        false,
        NULL,
        0,
        &editable_server_item,
        NULL,
        NULL,
        0,
        NULL,
        0,
        NULL,
        NULL,
        reject_bad_map_key,
        NULL,
    },
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "description",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_STRING,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "enabled",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_BOOL,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "offset",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_INT64,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "threshold",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_DOUBLE,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "mode",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_ENUM,
        mode_values,
        sizeof(mode_values) / sizeof(mode_values[0]),
        NULL,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc editable_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    editable_children,
    sizeof(editable_children) / sizeof(editable_children[0]),
    NULL,
    NULL,
    NULL,
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static void
remove_state_directory(const char *parent, const char *state_directory)
{
    DIR *directory = opendir(state_directory);

    if (directory != NULL) {
        struct dirent *entry;
        int directory_fd = dirfd(directory);

        while ((entry = readdir(directory)) != NULL) {
            if (strcmp(entry->d_name, ".") != 0 &&
                strcmp(entry->d_name, "..") != 0) {
                (void)unlinkat(directory_fd, entry->d_name, 0);
            }
        }
        (void)closedir(directory);
    }
    (void)rmdir(state_directory);
    (void)rmdir(parent);
}

static bool
path_exists(const char *path)
{
    struct stat metadata;

    return lstat(path, &metadata) == 0;
}

static bool
write_file(const char *path, const void *bytes, size_t length)
{
    int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    bool written = false;

    if (file < 0) {
        return false;
    }
    written = write(file, bytes, length) == (ssize_t)length;
    if (close(file) != 0) {
        written = false;
    }
    return written;
}

static char *
read_file(const char *path, size_t *length)
{
    struct stat metadata;
    char *contents;
    size_t offset = 0;
    int file;

    if (stat(path, &metadata) != 0 || metadata.st_size < 0) {
        return NULL;
    }
    file = open(path, O_RDONLY);
    if (file < 0) {
        return NULL;
    }
    contents = malloc((size_t)metadata.st_size + 1);
    if (contents == NULL) {
        (void)close(file);
        return NULL;
    }
    while (offset < (size_t)metadata.st_size) {
        ssize_t amount = read(
            file, contents + offset, (size_t)metadata.st_size - offset);
        if (amount <= 0) {
            free(contents);
            (void)close(file);
            return NULL;
        }
        offset += (size_t)amount;
    }
    (void)close(file);
    contents[offset] = '\0';
    *length = offset;
    return contents;
}

static bool
rewrite_pending_as_previous_v1(const char *path)
{
    size_t length = 0;
    char *bytes = read_file(path, &length);
    json_tokener *tokener = NULL;
    json_object *document = NULL;
    json_object *proposed_configuration = NULL;
    const char *serialized;
    bool rewritten = false;

    if (bytes == NULL) {
        return false;
    }
    tokener = json_tokener_new();
    if (tokener == NULL) {
        free(bytes);
        return false;
    }
    document = json_tokener_parse_ex(tokener, bytes, (int)length);
    free(bytes);
    if (json_tokener_get_error(tokener) != json_tokener_success ||
        json_object_get_type(document) != json_type_object ||
        !json_object_object_get_ex(
            document,
            "proposed_configuration",
            &proposed_configuration)) {
        goto cleanup;
    }
    json_object_object_add(
        document, "configuration", json_object_get(proposed_configuration));
    json_object_object_del(document, "proposed_configuration");
    json_object_object_del(document, "prior_configuration");
    serialized = json_object_to_json_string_ext(
        document, JSON_C_TO_STRING_PLAIN);
    if (serialized != NULL) {
        rewritten = write_file(path, serialized, strlen(serialized));
    }

cleanup:
    json_object_put(document);
    json_tokener_free(tokener);
    return rewritten;
}

static bool
pending_has_phase(
    const char *state_directory,
    const char *expected_phase)
{
    char path[1024];
    char expected[64];
    char *document;
    size_t length = 0;
    bool matches;

    (void)snprintf(path, sizeof(path), "%s/pending.json", state_directory);
    (void)snprintf(
        expected, sizeof(expected), "\"phase\":\"%s\"", expected_phase);
    document = read_file(path, &length);
    if (document == NULL) {
        return false;
    }
    matches = strstr(document, expected) != NULL;
    free(document);
    return matches;
}

static void
test_direct_open_exposes_virtual_empty_roots(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *root;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &empty_root_schema;
    config.retention_limit = 50;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_candidate(context) != NULL);
    CHECK(jushell_commit_context_committed(context) != NULL);
    CHECK(!jushell_commit_context_is_dirty(context));
    CHECK(jushell_commit_context_candidate_base_revision(context) == 0);
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(!path_exists(candidate_path));

    root = jushell_path_create("/", 1, &result);
    CHECK(root != NULL);
    CHECK(jushell_tree_contains(
        jushell_commit_context_candidate(context), root));
    CHECK(jushell_tree_contains(
        jushell_commit_context_committed(context), root));

    jushell_path_destroy(root);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    CHECK(!path_exists(candidate_path));
    remove_state_directory(parent, state_directory);
}

static void
test_clean_commit_is_a_no_op(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char current_path[1024];
    char revisions_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    (void)snprintf(
        revisions_path, sizeof(revisions_path), "%s/revisions", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &empty_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_commit_context_current_revision(context) == 0);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_NO_CHANGES);
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(!path_exists(current_path));
    CHECK(!path_exists(revisions_path));

    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_commit_rejects_missing_required_descendant(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char current_path[1024];
    char revisions_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {0};
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *profile;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    (void)snprintf(
        revisions_path, sizeof(revisions_path), "%s/revisions", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &required_root_schema;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = observe_finalize;
    config.finalize_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    profile = jushell_path_create(
        "/profile", strlen("/profile"), &result);
    result = jushell_commit_context_edit(context, profile);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_is_dirty(context));
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_VALIDATION_FAILED);
    CHECK(observation.apply_calls == 0);
    CHECK(observation.finalize_calls == 0);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(!path_exists(current_path));
    CHECK(!path_exists(revisions_path));

    jushell_path_destroy(profile);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_commit_rejects_whole_candidate_validation_failure(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char current_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {0};
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.candidate_validator = reject_whole_candidate;
    config.candidate_validator_context = &observation;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = observe_finalize;
    config.finalize_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "rejected", strlen("rejected"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_VALIDATION_FAILED);
    CHECK(observation.candidate_validation_calls == 1);
    CHECK(observation.apply_calls == 0);
    CHECK(observation.finalize_calls == 0);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(!path_exists(current_path));

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_apply_failure_keeps_candidate_dirty_and_publishes_nothing(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char current_path[1024];
    char pending_path[1024];
    char revisions_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {0};
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    (void)snprintf(
        revisions_path, sizeof(revisions_path), "%s/revisions", state_directory);
    observation.state_directory = state_directory;
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = failing_apply;
    config.apply_context = &observation;
    config.finalize = observe_finalize;
    config.finalize_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "applied", strlen("applied"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_APPLY_FAILED);
    CHECK(observation.apply_calls == 1);
    CHECK(observation.finalize_calls == 0);
    CHECK(observation.apply_candidate_is_snapshot);
    CHECK(observation.apply_committed_is_snapshot);
    CHECK(observation.apply_saw_candidate_value);
    CHECK(observation.apply_saw_committed_as_empty);
    CHECK(observation.apply_saw_prepared_pending);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(path_exists(candidate_path));
    CHECK(!path_exists(current_path));
    CHECK(!path_exists(pending_path));
    CHECK(!path_exists(revisions_path));

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_ambiguous_apply_reopens_recovery_and_accepts_new(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char current_path[1024];
    char pending_path[1024];
    char revisions_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .recovery_decision = JUSHELL_RECOVERY_ACCEPT_NEW,
        .ambiguous_apply_on_call = 1,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    (void)snprintf(
        revisions_path, sizeof(revisions_path), "%s/revisions", state_directory);
    observation.state_directory = state_directory;
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = ambiguous_apply;
    config.apply_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(observation.apply_calls == 1);
    CHECK(observation.apply_recorded_external_effect);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(jushell_commit_context_pending(context) != NULL);
    CHECK(strcmp(
              jushell_pending_commit_phase(
                  jushell_commit_context_pending(context)),
              "prepared") == 0);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(path_exists(candidate_path));
    CHECK(path_exists(pending_path));
    CHECK(!path_exists(current_path));
    CHECK(!path_exists(revisions_path));
    jushell_result_destroy(result);

    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_recovery_required(context));
    result = jushell_commit_context_recover(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(observation.recovery_calls == 1);
    CHECK(observation.recovery_prior_revision == 0);
    CHECK(observation.recovery_proposed_revision == 1);
    CHECK(observation.recovery_saw_prior_empty);
    CHECK(observation.recovery_saw_proposed_value);
    CHECK(!jushell_commit_context_recovery_required(context));
    CHECK(jushell_commit_context_pending(context) == NULL);
    CHECK(!path_exists(pending_path));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_ambiguous_apply_can_restore_prior(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char pending_path[1024];
    char proposed_revision_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .recovery_decision = JUSHELL_RECOVERY_RESTORE_PRIOR,
        .ambiguous_apply_on_call = 2,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    (void)snprintf(
        proposed_revision_path,
        sizeof(proposed_revision_path),
        "%s/revisions/00000000000000000002.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = ambiguous_apply;
    config.apply_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "before", strlen("before"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 1);
    jushell_result_destroy(result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(observation.apply_calls == 2);
    CHECK(observation.apply_recorded_external_effect);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(jushell_commit_context_pending(context) != NULL);
    CHECK(strcmp(
              jushell_pending_commit_phase(
                  jushell_commit_context_pending(context)),
              "prepared") == 0);
    CHECK(jushell_pending_commit_prior_revision(
              jushell_commit_context_pending(context)) == 1);
    CHECK(jushell_pending_commit_proposed_revision(
              jushell_commit_context_pending(context)) == 2);
    CHECK(path_exists(pending_path));
    CHECK(!path_exists(proposed_revision_path));
    jushell_result_destroy(result);

    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_recovery_required(context));
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(observation.recovery_calls == 1);
    CHECK(observation.recovery_prior_revision == 1);
    CHECK(observation.recovery_proposed_revision == 2);
    CHECK(!observation.recovery_saw_prior_empty);
    CHECK(observation.recovery_saw_proposed_value);
    CHECK(!jushell_commit_context_recovery_required(context));
    CHECK(jushell_commit_context_pending(context) == NULL);
    CHECK(!path_exists(pending_path));
    CHECK(!path_exists(proposed_revision_path));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "before") == 0);
    }
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "before") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_previous_v1_pending_commit_reopens_in_recovery_mode(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char pending_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .ambiguous_apply_on_call = 1,
        .recovery_decision = JUSHELL_RECOVERY_ACCEPT_NEW,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_pending_commit *pending;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    observation.state_directory = state_directory;
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = ambiguous_apply;
    config.apply_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    CHECK(rewrite_pending_as_previous_v1(pending_path));
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    if (context == NULL) {
        fprintf(
            stderr,
            "previous v1 pending open failed: %s\n",
            result == NULL ? "no result" : jushell_result_message(result));
        jushell_path_destroy(description);
        jushell_result_destroy(result);
        remove_state_directory(parent, state_directory);
        return;
    }
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_recovery_required(context));
    pending = jushell_commit_context_pending(context);
    CHECK(pending != NULL);
    if (pending != NULL) {
        CHECK(jushell_pending_commit_prior_revision(pending) == 0);
        CHECK(jushell_pending_commit_proposed_revision(pending) == 1);
        CHECK(!jushell_tree_contains(
            jushell_pending_commit_prior_configuration(pending),
            description));
        stored = jushell_tree_get(
            jushell_pending_commit_proposed_configuration(pending),
            description,
            &result);
        CHECK(stored != NULL);
        if (stored != NULL) {
            CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
        }
    }

    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(observation.recovery_calls == 1);
    CHECK(!jushell_commit_context_recovery_required(context));
    CHECK(!path_exists(pending_path));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_successful_commit_publishes_revision_and_reopens(void)
{
    static const char expected_checksum[] =
        "1a98e946b1ade30b4e8e14c2141438e0a2ac227fe1b7d431dbb370928c557b89";
    static const char host_metadata[] = "{\"request\":\"deploy\"}";
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char current_path[1024];
    char pending_path[1024];
    char revision_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {0};
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;
    char *current_document;
    char *revision_document;
    size_t current_length = 0;
    size_t revision_length = 0;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    (void)snprintf(
        revision_path,
        sizeof(revision_path),
        "%s/revisions/00000000000000000001.json",
        state_directory);
    observation.state_directory = state_directory;
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.host_metadata = host_metadata;
    config.host_metadata_length = sizeof(host_metadata) - 1;
    config.apply = successful_apply;
    config.apply_context = &observation;
    config.finalize = inspect_finalize;
    config.finalize_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    string_node_validations = 0;
    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    if (result != NULL &&
        jushell_result_status(result) != JUSHELL_STATUS_OK) {
        fprintf(stderr, "commit failed: %s\n", jushell_result_message(result));
    }
    CHECK(observation.apply_calls == 1);
    CHECK(observation.finalize_calls == 1);
    CHECK(observation.apply_saw_candidate_value);
    CHECK(observation.apply_saw_committed_as_empty);
    CHECK(observation.apply_saw_unpublished_state);
    CHECK(observation.apply_saw_prepared_pending);
    CHECK(string_node_validations > 0);
    CHECK(observation.finalize_saw_published_state);
    CHECK(observation.finalized_revision == 1);
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }
    CHECK(!path_exists(candidate_path));
    CHECK(path_exists(current_path));
    CHECK(path_exists(revision_path));
    CHECK(!path_exists(pending_path));

    current_document = read_file(current_path, &current_length);
    revision_document = read_file(revision_path, &revision_length);
    CHECK(current_document != NULL);
    CHECK(revision_document != NULL);
    if (current_document != NULL && revision_document != NULL) {
        CHECK(current_length == revision_length);
        CHECK(memcmp(current_document, revision_document, current_length) == 0);
        CHECK(strstr(current_document, "\"format_version\":1") != NULL);
        CHECK(strstr(current_document, "\"id\":1") != NULL);
        CHECK(strstr(current_document, "\"parent_id\":null") != NULL);
        CHECK(strstr(current_document, "\"committed_at\":\"") != NULL);
        CHECK(strstr(current_document, expected_checksum) != NULL);
        CHECK(strstr(
                  current_document,
                  "\"metadata\":{\"request\":\"deploy\"}") != NULL);
        CHECK(strstr(current_document, "\"description\":\"edge\"") != NULL);
    }
    free(current_document);
    free(revision_document);

    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_finalize_failure_reopens_recovery_and_accepts_new(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char pending_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .finalize_calls = 0,
        .fail_finalize = true,
        .recovery_decision = JUSHELL_RECOVERY_ACCEPT_NEW,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = failing_finalize;
    config.finalize_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(path_exists(pending_path));
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(jushell_commit_context_pending(context) != NULL);
    CHECK(strcmp(
              jushell_pending_commit_phase(
                  jushell_commit_context_pending(context)),
              "published") == 0);
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    jushell_result_destroy(result);

    result = jushell_commit_context_set_text(
        context, description, "blocked", strlen("blocked"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    result = jushell_commit_context_edit(context, description);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    result = jushell_commit_context_delete(context, description);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    result = jushell_commit_context_rollback(context, 0);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    result = jushell_commit_context_rollback_to(context, 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    result = jushell_commit_context_discard(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);

    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(jushell_commit_context_pending(context) != NULL);
    result = jushell_commit_context_recover(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(observation.recovery_calls == 1);
    CHECK(observation.recovery_prior_revision == 0);
    CHECK(observation.recovery_proposed_revision == 1);
    CHECK(observation.recovery_saw_prior_empty);
    CHECK(observation.recovery_saw_proposed_value);
    CHECK(!jushell_commit_context_recovery_required(context));
    CHECK(jushell_commit_context_pending(context) == NULL);
    CHECK(!path_exists(pending_path));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_recovery_can_restore_prior_and_reuse_revision_id(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char proposed_revision_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .recovery_decision = JUSHELL_RECOVERY_RESTORE_PRIOR,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        proposed_revision_path,
        sizeof(proposed_revision_path),
        "%s/revisions/00000000000000000002.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = failing_finalize;
    config.finalize_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "before", strlen("before"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 1);
    jushell_result_destroy(result);

    observation.fail_finalize = true;
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(jushell_commit_context_current_revision(context) == 2);
    CHECK(jushell_commit_context_pending(context) != NULL);
    CHECK(jushell_pending_commit_prior_revision(
              jushell_commit_context_pending(context)) == 1);
    CHECK(jushell_pending_commit_proposed_revision(
              jushell_commit_context_pending(context)) == 2);
    jushell_result_destroy(result);

    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_recovery_required(context));
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(observation.recovery_calls == 1);
    CHECK(observation.recovery_prior_revision == 1);
    CHECK(observation.recovery_proposed_revision == 2);
    CHECK(!observation.recovery_saw_prior_empty);
    CHECK(observation.recovery_saw_proposed_value);
    CHECK(jushell_commit_context_current_revision(context) == 1);
    CHECK(!jushell_commit_context_is_dirty(context));
    CHECK(!path_exists(proposed_revision_path));
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "before") == 0);
    }
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "before") == 0);
    }
    jushell_result_destroy(result);

    observation.fail_finalize = false;
    result = jushell_commit_context_set_text(
        context, description, "after recovery", strlen("after recovery"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 2);
    CHECK(path_exists(proposed_revision_path));

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_missing_or_failing_recovery_keeps_mutation_blocked(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char pending_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .fail_finalize = true,
        .recovery_decision = JUSHELL_RECOVERY_ACCEPT_NEW,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = failing_finalize;
    config.finalize_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(path_exists(pending_path));
    result = jushell_commit_context_set_text(
        context, description, "blocked", strlen("blocked"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    config.recovery = failing_recover;
    config.recovery_context = &observation;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(strcmp(
              jushell_result_message(result),
              "consumer recovery failed") == 0);
    CHECK(observation.recovery_calls == 1);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(path_exists(pending_path));
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    config.recovery = recover_commit;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!path_exists(pending_path));

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_revision_publication_failure_requires_and_recovers(void)
{
    static const char sentinel[] = "existing revision";
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char revisions_path[1024];
    char revision_path[1024];
    char pending_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .recovery_decision = JUSHELL_RECOVERY_ACCEPT_NEW,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        revisions_path, sizeof(revisions_path), "%s/revisions", state_directory);
    (void)snprintf(
        revision_path,
        sizeof(revision_path),
        "%s/revisions/00000000000000000001.json",
        state_directory);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = observe_finalize;
    config.finalize_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(mkdir(revisions_path, 0700) == 0);
    CHECK(write_file(revision_path, sentinel, sizeof(sentinel) - 1));

    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(observation.apply_calls == 1);
    CHECK(observation.finalize_calls == 0);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(pending_has_phase(state_directory, "applied"));
    CHECK(path_exists(pending_path));
    jushell_result_destroy(result);

    CHECK(unlink(revision_path) == 0);
    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_commit_context_recovery_required(context));
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!path_exists(pending_path));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_current_publication_failure_requires_and_recovers(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char current_path[1024];
    char pending_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .recovery_decision = JUSHELL_RECOVERY_ACCEPT_NEW,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = observe_finalize;
    config.finalize_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(mkdir(current_path, 0700) == 0);

    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(observation.apply_calls == 1);
    CHECK(observation.finalize_calls == 0);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(pending_has_phase(state_directory, "applied"));
    CHECK(path_exists(pending_path));
    jushell_result_destroy(result);

    CHECK(rmdir(current_path) == 0);
    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_commit_context_recovery_required(context));
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!path_exists(pending_path));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_candidate_clearing_failure_requires_and_recovers(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char pending_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct commit_observation observation = {
        .recovery_decision = JUSHELL_RECOVERY_ACCEPT_NEW,
    };
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    config.apply = observe_apply;
    config.apply_context = &observation;
    config.finalize = observe_finalize;
    config.finalize_context = &observation;
    config.recovery = recover_commit;
    config.recovery_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "edge", strlen("edge"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(unlink(candidate_path) == 0);
    CHECK(mkdir(candidate_path, 0700) == 0);

    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(observation.apply_calls == 1);
    CHECK(observation.finalize_calls == 0);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(pending_has_phase(state_directory, "applied"));
    CHECK(path_exists(pending_path));
    jushell_result_destroy(result);

    CHECK(rmdir(candidate_path) == 0);
    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_commit_context_recovery_required(context));
    CHECK(!jushell_commit_context_is_dirty(context));
    result = jushell_commit_context_recover(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!path_exists(pending_path));
    CHECK(jushell_commit_context_current_revision(context) == 1);
    stored = jushell_tree_get(
        jushell_commit_context_committed(context), description, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_revision_ids_are_monotonic_and_record_parent(void)
{
    static const char second_checksum[] =
        "bcbcfab72630bc473d6499ad0680424e44a539a4f3e4850a2eedf13d778f0872";
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char current_path[1024];
    char first_revision_path[1024];
    char second_revision_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    char *current_document;
    size_t current_length = 0;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    (void)snprintf(
        first_revision_path,
        sizeof(first_revision_path),
        "%s/revisions/00000000000000000001.json",
        state_directory);
    (void)snprintf(
        second_revision_path,
        sizeof(second_revision_path),
        "%s/revisions/00000000000000000002.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "first", strlen("first"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 1);
    jushell_result_destroy(result);

    result = jushell_commit_context_set_text(
        context, description, "second", strlen("second"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 2);
    CHECK(path_exists(first_revision_path));
    CHECK(path_exists(second_revision_path));

    current_document = read_file(current_path, &current_length);
    CHECK(current_document != NULL);
    if (current_document != NULL) {
        CHECK(strstr(current_document, "\"id\":2") != NULL);
        CHECK(strstr(current_document, "\"parent_id\":1") != NULL);
        CHECK(strstr(current_document, second_checksum) != NULL);
        CHECK(strstr(current_document, "\"description\":\"second\"") != NULL);
    }
    free(current_document);
    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_commit_context_current_revision(context) == 2);
    CHECK(!jushell_commit_context_is_dirty(context));
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_commit_does_not_overwrite_existing_revision(void)
{
    static const char sentinel[] = "existing revision";
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char revisions_path[1024];
    char revision_path[1024];
    char current_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;
    char *revision_document;
    size_t revision_length = 0;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        revisions_path, sizeof(revisions_path), "%s/revisions", state_directory);
    (void)snprintf(
        revision_path,
        sizeof(revision_path),
        "%s/revisions/00000000000000000001.json",
        state_directory);
    (void)snprintf(
        current_path, sizeof(current_path), "%s/current.json", state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &empty_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    CHECK(mkdir(revisions_path, 0700) == 0);
    CHECK(write_file(revision_path, sentinel, sizeof(sentinel) - 1));
    description = jushell_path_create("/", 1, &result);
    result = jushell_commit_context_edit(context, description);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_commit_context_commit(context);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) != JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(!path_exists(current_path));
    revision_document = read_file(revision_path, &revision_length);
    CHECK(revision_document != NULL);
    if (revision_document != NULL) {
        CHECK(revision_length == sizeof(sentinel) - 1);
        CHECK(memcmp(revision_document, sentinel, revision_length) == 0);
    }
    free(revision_document);

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_pending_commit_blocks_candidate_mutation(void)
{
    static const char pending_document[] = "{\"format_version\":1}";
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char pending_path[1024];
    char candidate_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *description;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        pending_path, sizeof(pending_path), "%s/pending.json", state_directory);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    CHECK(write_file(
        pending_path, pending_document, sizeof(pending_document) - 1));
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "blocked", strlen("blocked"));
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_RECOVERY_REQUIRED);
    CHECK(!jushell_commit_context_is_dirty(context));
    CHECK(!path_exists(candidate_path));

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_accepted_mutation_persists_and_reopens(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *target;
    jushell_value *value;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    target = jushell_path_create(
        "/description", strlen("/description"), &result);
    value = jushell_value_string("edge", 4, NULL);
    CHECK(target != NULL);
    CHECK(value != NULL);
    result = jushell_commit_context_set(context, target, value);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    if (result != NULL &&
        jushell_result_status(result) != JUSHELL_STATUS_OK) {
        fprintf(stderr, "set failed: %s\n", jushell_result_message(result));
    }
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(path_exists(candidate_path));
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }
    CHECK(!jushell_tree_contains(
        jushell_commit_context_committed(context), target));

    jushell_path_destroy(target);
    jushell_value_destroy(value);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(jushell_commit_context_candidate_base_revision(context) == 0);
    target = jushell_path_create(
        "/description", strlen("/description"), &result);
    CHECK(target != NULL);
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }
    CHECK(!jushell_tree_contains(
        jushell_commit_context_committed(context), target));

    jushell_path_destroy(target);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_failed_mutation_leaves_memory_and_document_unchanged(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *target;
    jushell_value *value;
    const jushell_value *stored;
    char *before;
    char *after;
    size_t before_length;
    size_t after_length;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    target = jushell_path_create(
        "/description", strlen("/description"), &result);
    value = jushell_value_string("edge", 4, NULL);
    result = jushell_commit_context_set(context, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_value_destroy(value);

    before = read_file(candidate_path, &before_length);
    CHECK(before != NULL);
    value = jushell_value_int64(7, NULL);
    result = jushell_commit_context_set(context, target, value);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    jushell_value_destroy(value);

    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "edge") == 0);
    }
    jushell_result_destroy(result);
    after = read_file(candidate_path, &after_length);
    CHECK(after != NULL);
    CHECK(before_length == after_length);
    if (before != NULL && after != NULL &&
        before_length == after_length) {
        CHECK(memcmp(before, after, before_length) == 0);
    }

    free(before);
    free(after);
    jushell_path_destroy(target);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_named_list_identity_validator_rejects_new_item(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *target;
    char *before;
    char *after;
    size_t before_length;
    size_t after_length;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &editable_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    target = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    result = jushell_commit_context_set_text(context, target, "1500", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    before = read_file(candidate_path, &before_length);
    CHECK(before != NULL);
    target = jushell_path_create(
        "/interfaces/_reserved/mtu",
        strlen("/interfaces/_reserved/mtu"),
        &result);
    result = jushell_commit_context_set_text(context, target, "1500", 4);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_VALIDATION_FAILED);
    CHECK(strcmp(
              jushell_result_message(result), "interface name rejected") == 0);
    CHECK(strcmp(
              jushell_result_path(result), "/interfaces/_reserved/mtu") == 0);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(context), target));
    jushell_result_destroy(result);
    after = read_file(candidate_path, &after_length);
    CHECK(after != NULL);
    CHECK(before_length == after_length);
    if (before != NULL && after != NULL &&
        before_length == after_length) {
        CHECK(memcmp(before, after, before_length) == 0);
    }

    free(before);
    free(after);
    jushell_path_destroy(target);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_typed_text_mutations_and_named_list_order_persist(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *target;
    const jushell_value *stored;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &editable_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);

    target = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    result = jushell_commit_context_set_text(context, target, "1500", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    target = jushell_path_create(
        "/interfaces/lan/mtu", strlen("/interfaces/lan/mtu"), &result);
    result = jushell_commit_context_set_text(context, target, "1400", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_uint64(stored) == 1400);
    jushell_result_destroy(result);

    result = jushell_commit_context_set_text(context, target, "nope", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_uint64(stored) == 1400);
    jushell_result_destroy(result);
    result = jushell_commit_context_set_text(context, target, "0", 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_VALIDATION_FAILED);
    jushell_result_destroy(result);
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_uint64(stored) == 1400);
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    target = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, target, "edge router", 11);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    target = jushell_path_create("/enabled", strlen("/enabled"), &result);
    result = jushell_commit_context_set_text(context, target, "true", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    target = jushell_path_create("/offset", strlen("/offset"), &result);
    result = jushell_commit_context_set_text(context, target, "-7", 2);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    target = jushell_path_create(
        "/threshold", strlen("/threshold"), &result);
    result = jushell_commit_context_set_text(context, target, "1.5", 3);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    target = jushell_path_create("/mode", strlen("/mode"), &result);
    result = jushell_commit_context_set_text(context, target, "inet", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_set_text(context, target, "ipx", 3);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(jushell_value_as_string(stored, NULL), "inet") == 0);
    }
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    target = jushell_path_create(
        "/servers/bad/port", strlen("/servers/bad/port"), &result);
    result = jushell_commit_context_set_text(context, target, "8080", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(strcmp(jushell_result_message(result), "map key rejected") == 0);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(context), target));
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    target = jushell_path_create("/interfaces", strlen("/interfaces"), &result);
    CHECK(target != NULL);
    CHECK(strcmp(
              jushell_tree_child_name_at(
                  jushell_commit_context_candidate(context), target, 0),
              "wan") == 0);
    CHECK(strcmp(
              jushell_tree_child_name_at(
                  jushell_commit_context_candidate(context), target, 1),
              "lan") == 0);
    CHECK(jushell_tree_child_name_at(
              jushell_commit_context_candidate(context), target, 2) == NULL);
    jushell_path_destroy(target);

    jushell_commit_context_close(context);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    target = jushell_path_create("/interfaces", strlen("/interfaces"), &result);
    CHECK(target != NULL);
    CHECK(strcmp(
              jushell_tree_child_name_at(
                  jushell_commit_context_candidate(context), target, 0),
              "wan") == 0);
    CHECK(strcmp(
              jushell_tree_child_name_at(
                  jushell_commit_context_candidate(context), target, 1),
              "lan") == 0);
    jushell_path_destroy(target);
    target = jushell_path_create(
        "/description", strlen("/description"), &result);
    stored = jushell_tree_get(
        jushell_commit_context_candidate(context), target, &result);
    CHECK(stored != NULL);
    if (stored != NULL) {
        CHECK(strcmp(
                  jushell_value_as_string(stored, NULL),
                  "edge router") == 0);
    }
    jushell_path_destroy(target);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_edit_and_delete_persist_through_commit_context(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *container;
    jushell_path *leaf;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &editable_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    container = jushell_path_create(
        "/servers/api", strlen("/servers/api"), &result);
    result = jushell_commit_context_edit(context, container);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(jushell_tree_contains(
        jushell_commit_context_candidate(context), container));

    result = jushell_commit_context_delete(context, container);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(context), container));
    result = jushell_commit_context_delete(context, container);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_PATH);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(context), container));
    jushell_path_destroy(container);

    container = jushell_path_create(
        "/servers/api", strlen("/servers/api"), &result);
    result = jushell_commit_context_edit(context, container);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    leaf = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    result = jushell_commit_context_set_text(context, leaf, "1500", 4);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);

    jushell_path_destroy(leaf);
    jushell_path_destroy(container);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    container = jushell_path_create(
        "/servers/api", strlen("/servers/api"), &result);
    CHECK(jushell_tree_contains(
        jushell_commit_context_candidate(context), container));
    leaf = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    CHECK(jushell_tree_contains(
        jushell_commit_context_candidate(context), leaf));
    result = jushell_commit_context_delete(context, leaf);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(context), leaf));

    jushell_path_destroy(leaf);
    jushell_path_destroy(container);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);

    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    leaf = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(context), leaf));
    jushell_path_destroy(leaf);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static jushell_status
open_commit_in_child(const jushell_commit_config *config)
{
    int pipe_fds[2];
    pid_t child;
    jushell_status status = JUSHELL_STATUS_INTERNAL_ERROR;

    CHECK(pipe(pipe_fds) == 0);
    child = fork();
    CHECK(child >= 0);
    if (child == 0) {
        jushell_result *result = NULL;
        jushell_commit_context *context;
        int status_value;

        (void)close(pipe_fds[0]);
        context = jushell_commit_context_open(config, &result);
        status_value =
            context == NULL ? (int)jushell_result_status(result)
                            : (int)JUSHELL_STATUS_OK;
        jushell_commit_context_close(context);
        jushell_result_destroy(result);
        (void)write(pipe_fds[1], &status_value, sizeof(status_value));
        (void)close(pipe_fds[1]);
        _exit(0);
    }
    (void)close(pipe_fds[1]);
    CHECK(read(pipe_fds[0], &status, sizeof(status)) == sizeof(status));
    (void)close(pipe_fds[0]);
    CHECK(waitpid(child, NULL, 0) == child);
    return status;
}

static void
test_commit_context_owns_writer_lock(void)
{
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &empty_root_schema;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(open_commit_in_child(&config) == JUSHELL_STATUS_STATE_LOCKED);
    jushell_commit_context_close(context);
    CHECK(open_commit_in_child(&config) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    remove_state_directory(parent, state_directory);
}

static void
test_candidate_base_revision_survives_later_mutations(void)
{
    static const char candidate_document[] =
        "{\"format_version\":1,\"base_revision\":42,"
        "\"configuration\":{\"description\":\"before\"}}";
    char parent_template[] = "/tmp/jushell-commit-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_state_store *store;
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_result *result = NULL;
    jushell_path *target;
    char *document;
    size_t length;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    jushell_result_destroy(result);
    result = jushell_state_store_write_document(
        store,
        "candidate.json",
        candidate_document,
        sizeof(candidate_document) - 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_state_store_close(store);

    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &string_root_schema;
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 42);
    CHECK(jushell_commit_context_current_revision(context) == 0);
    CHECK(jushell_commit_context_is_dirty(context));
    target = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(context, target, "after", 5);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);

    document = read_file(candidate_path, &length);
    CHECK(document != NULL);
    if (document != NULL) {
        CHECK(strstr(document, "\"base_revision\":42") != NULL);
        CHECK(strstr(document, "\"description\":\"after\"") != NULL);
    }

    free(document);
    jushell_path_destroy(target);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

int
main(void)
{
    test_direct_open_exposes_virtual_empty_roots();
    test_clean_commit_is_a_no_op();
    test_commit_rejects_missing_required_descendant();
    test_commit_rejects_whole_candidate_validation_failure();
    test_apply_failure_keeps_candidate_dirty_and_publishes_nothing();
    test_ambiguous_apply_reopens_recovery_and_accepts_new();
    test_ambiguous_apply_can_restore_prior();
    test_previous_v1_pending_commit_reopens_in_recovery_mode();
    test_successful_commit_publishes_revision_and_reopens();
    test_finalize_failure_reopens_recovery_and_accepts_new();
    test_recovery_can_restore_prior_and_reuse_revision_id();
    test_missing_or_failing_recovery_keeps_mutation_blocked();
    test_revision_publication_failure_requires_and_recovers();
    test_current_publication_failure_requires_and_recovers();
    test_candidate_clearing_failure_requires_and_recovers();
    test_revision_ids_are_monotonic_and_record_parent();
    test_commit_does_not_overwrite_existing_revision();
    test_pending_commit_blocks_candidate_mutation();
    test_accepted_mutation_persists_and_reopens();
    test_failed_mutation_leaves_memory_and_document_unchanged();
    test_named_list_identity_validator_rejects_new_item();
    test_typed_text_mutations_and_named_list_order_persist();
    test_edit_and_delete_persist_through_commit_context();
    test_commit_context_owns_writer_lock();
    test_candidate_base_revision_survives_later_mutations();
    if (failures != 0) {
        fprintf(stderr, "%d commit check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
