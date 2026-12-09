#include <jushell/commit.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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
        NULL,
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
