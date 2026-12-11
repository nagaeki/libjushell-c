#include <jushell/commit.h>
#include <jushell/revision.h>

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

static const jushell_node_desc description_child = {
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
};

static const jushell_node_desc history_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    &description_child,
    1,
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

struct cleanup_observation {
    char revisions_path[1024];
};

static jushell_status
make_revisions_read_only_after_second_publication(
    void *context,
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result *result)
{
    struct cleanup_observation *observation = context;

    (void)commit;
    (void)result;
    if (revision_id == 2 &&
        chmod(observation->revisions_path, 0500) != 0) {
        return JUSHELL_STATUS_IO_ERROR;
    }
    return JUSHELL_STATUS_OK;
}

static void
remove_state_directory(const char *parent, const char *state_directory)
{
    char revisions_path[1024];
    DIR *revisions;
    DIR *directory;

    (void)snprintf(
        revisions_path,
        sizeof(revisions_path),
        "%s/revisions",
        state_directory);
    revisions = opendir(revisions_path);
    if (revisions != NULL) {
        struct dirent *entry;
        int revisions_fd = dirfd(revisions);

        while ((entry = readdir(revisions)) != NULL) {
            if (strcmp(entry->d_name, ".") != 0 &&
                strcmp(entry->d_name, "..") != 0) {
                (void)unlinkat(revisions_fd, entry->d_name, 0);
            }
        }
        (void)closedir(revisions);
        (void)rmdir(revisions_path);
    }

    directory = opendir(state_directory);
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

static void
configure(
    jushell_commit_config *config,
    const char *state_directory,
    const char *metadata)
{
    memset(config, 0, sizeof(*config));
    config->abi_version = JUSHELL_ABI_VERSION;
    config->struct_size = sizeof(*config);
    config->state_directory = state_directory;
    config->schema = &history_root_schema;
    config->host_metadata = metadata;
    config->host_metadata_length = strlen(metadata);
}

static bool
commit_description(
    jushell_commit_context *context,
    const char *description)
{
    jushell_result *result = NULL;
    jushell_path *path = jushell_path_create(
        "/description", strlen("/description"), &result);
    bool committed = false;

    CHECK(path != NULL);
    if (path != NULL) {
        result = jushell_commit_context_set_text(
            context, path, description, strlen(description));
        CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
        jushell_result_destroy(result);
        result = jushell_commit_context_commit(context);
        CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
        committed = jushell_result_status(result) == JUSHELL_STATUS_OK;
        jushell_result_destroy(result);
    }
    jushell_path_destroy(path);
    return committed;
}

static bool
path_exists(const char *path)
{
    struct stat metadata;

    return lstat(path, &metadata) == 0;
}

static bool
description_equals(const jushell_tree *tree, const char *expected)
{
    jushell_result *result = NULL;
    jushell_path *path = jushell_path_create(
        "/description", strlen("/description"), &result);
    const jushell_value *value =
        path == NULL ? NULL : jushell_tree_get(tree, path, &result);
    bool equal =
        value != NULL &&
        strcmp(jushell_value_as_string(value, NULL), expected) == 0;

    jushell_result_destroy(result);
    jushell_path_destroy(path);
    return equal;
}

static void
test_history_is_newest_first_and_preserves_metadata(void)
{
    static const char first_metadata[] = "{\"request\":\"first\"}";
    static const char reopen_metadata[] = "{\"request\":\"reopen\"}";
    char parent_template[] = "/tmp/jushell-history-test-XXXXXX";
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
    configure(&config, state_directory, first_metadata);

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(commit_description(context, "one"));
    CHECK(commit_description(context, "two"));
    CHECK(commit_description(context, "three"));
    jushell_commit_context_close(context);

    configure(&config, state_directory, reopen_metadata);
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_history_count(context) == 3);
    for (size_t i = 0; i < 3; ++i) {
        const jushell_history_entry *entry =
            jushell_commit_context_history_entry(context, i);
        size_t metadata_length = 0;

        CHECK(entry != NULL);
        if (entry == NULL) {
            continue;
        }
        CHECK(jushell_history_entry_revision_id(entry) == 3 - i);
        CHECK(jushell_history_entry_parent_id(entry) == 2 - i);
        CHECK(jushell_history_entry_is_current(entry) == (i == 0));
        CHECK(jushell_history_entry_committed_at(entry) != NULL);
        CHECK(strlen(jushell_history_entry_committed_at(entry)) == 20);
        CHECK(jushell_history_entry_committed_at(entry)[19] == 'Z');
        CHECK(jushell_history_entry_checksum(entry) != NULL);
        CHECK(strlen(jushell_history_entry_checksum(entry)) == 64);
        CHECK(jushell_history_entry_metadata(entry, &metadata_length) != NULL);
        CHECK(metadata_length == strlen(first_metadata));
        CHECK(memcmp(
                  jushell_history_entry_metadata(entry, NULL),
                  first_metadata,
                  metadata_length) == 0);
    }

    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_default_retention_and_current_context_history_are_bounded(void)
{
    char parent_template[] = "/tmp/jushell-history-test-XXXXXX";
    char state_directory[1024];
    char second_revision_path[1024];
    char third_revision_path[1024];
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
        second_revision_path,
        sizeof(second_revision_path),
        "%s/revisions/00000000000000000002.json",
        state_directory);
    (void)snprintf(
        third_revision_path,
        sizeof(third_revision_path),
        "%s/revisions/00000000000000000003.json",
        state_directory);
    configure(&config, state_directory, "{}");

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    for (unsigned value = 1; value <= 52; ++value) {
        char description[16];

        (void)snprintf(description, sizeof(description), "value-%u", value);
        CHECK(commit_description(context, description));
        CHECK(jushell_commit_context_history_count(context) ==
              (value < 50 ? value : 50));
        CHECK(jushell_commit_context_history_entry(context, 0) != NULL);
        CHECK(jushell_history_entry_revision_id(
                  jushell_commit_context_history_entry(context, 0)) ==
              value);
        CHECK(jushell_history_entry_is_current(
                  jushell_commit_context_history_entry(context, 0)));
    }
    CHECK(jushell_commit_context_history_count(context) == 50);
    CHECK(jushell_history_entry_revision_id(
              jushell_commit_context_history_entry(context, 49)) == 3);
    CHECK(!path_exists(second_revision_path));
    CHECK(path_exists(third_revision_path));
    jushell_commit_context_close(context);

    configure(&config, state_directory, "{}");
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_history_count(context) == 50);
    CHECK(jushell_history_entry_revision_id(
              jushell_commit_context_history_entry(context, 49)) == 3);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_custom_retention_limit_is_honored(void)
{
    char parent_template[] = "/tmp/jushell-history-test-XXXXXX";
    char state_directory[1024];
    char second_revision_path[1024];
    char third_revision_path[1024];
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
        second_revision_path,
        sizeof(second_revision_path),
        "%s/revisions/00000000000000000002.json",
        state_directory);
    (void)snprintf(
        third_revision_path,
        sizeof(third_revision_path),
        "%s/revisions/00000000000000000003.json",
        state_directory);
    configure(&config, state_directory, "{}");
    config.retention_limit = 2;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(commit_description(context, "one"));
    CHECK(commit_description(context, "two"));
    CHECK(commit_description(context, "three"));
    CHECK(commit_description(context, "four"));
    CHECK(jushell_commit_context_history_count(context) == 2);
    CHECK(jushell_history_entry_revision_id(
              jushell_commit_context_history_entry(context, 0)) == 4);
    CHECK(jushell_history_entry_revision_id(
              jushell_commit_context_history_entry(context, 1)) == 3);
    CHECK(!path_exists(second_revision_path));
    CHECK(path_exists(third_revision_path));
    jushell_commit_context_close(context);

    configure(&config, state_directory, "{}");
    config.retention_limit = 2;
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_commit_context_history_count(context) == 2);
    CHECK(jushell_history_entry_revision_id(
              jushell_commit_context_history_entry(context, 0)) == 4);
    CHECK(jushell_history_entry_revision_id(
              jushell_commit_context_history_entry(context, 1)) == 3);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_relative_and_absolute_rollback_persist_a_dirty_candidate(void)
{
    char parent_template[] = "/tmp/jushell-history-test-XXXXXX";
    char state_directory[1024];
    char candidate_path[1024];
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
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    configure(&config, state_directory, "{}");

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    CHECK(commit_description(context, "one"));
    CHECK(commit_description(context, "two"));
    CHECK(commit_description(context, "three"));

    result = jushell_commit_context_rollback(context, 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 2);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "two"));
    CHECK(description_equals(
        jushell_commit_context_committed(context), "three"));
    CHECK(jushell_commit_context_history_count(context) == 3);
    CHECK(path_exists(candidate_path));
    jushell_commit_context_close(context);

    configure(&config, state_directory, "{}");
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 2);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "two"));

    result = jushell_commit_context_rollback_to(context, 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 1);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "one"));
    CHECK(description_equals(
        jushell_commit_context_committed(context), "three"));
    CHECK(jushell_commit_context_history_count(context) == 3);

    result = jushell_commit_context_rollback(context, 99);
    CHECK(jushell_result_status(result) ==
          JUSHELL_STATUS_REVISION_NOT_FOUND);
    jushell_result_destroy(result);
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "one"));

    result = jushell_commit_context_rollback_to(context, 99);
    CHECK(jushell_result_status(result) ==
          JUSHELL_STATUS_REVISION_NOT_FOUND);
    jushell_result_destroy(result);
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "one"));

    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_rollback_rejects_pruned_revision_without_changing_candidate(void)
{
    char parent_template[] = "/tmp/jushell-history-test-XXXXXX";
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
    configure(&config, state_directory, "{}");
    config.retention_limit = 2;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    CHECK(commit_description(context, "one"));
    CHECK(commit_description(context, "two"));
    CHECK(commit_description(context, "three"));

    result = jushell_commit_context_rollback_to(context, 1);
    CHECK(jushell_result_status(result) ==
          JUSHELL_STATUS_REVISION_NOT_FOUND);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 3);
    CHECK(!jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "three"));
    CHECK(description_equals(
        jushell_commit_context_committed(context), "three"));

    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_discard_restores_and_persists_clean_candidate(void)
{
    char parent_template[] = "/tmp/jushell-history-test-XXXXXX";
    char state_directory[1024];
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
        candidate_path,
        sizeof(candidate_path),
        "%s/candidate.json",
        state_directory);
    configure(&config, state_directory, "{}");

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    CHECK(commit_description(context, "one"));
    CHECK(commit_description(context, "two"));
    CHECK(commit_description(context, "three"));
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "dirty", strlen("dirty"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "dirty"));

    result = jushell_commit_context_discard(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 3);
    CHECK(!jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "three"));
    CHECK(description_equals(
        jushell_commit_context_committed(context), "three"));
    CHECK(jushell_commit_context_history_count(context) == 3);
    CHECK(path_exists(candidate_path));
    jushell_path_destroy(description);
    jushell_commit_context_close(context);

    configure(&config, state_directory, "{}");
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_candidate_base_revision(context) == 3);
    CHECK(!jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "three"));
    CHECK(jushell_commit_context_history_count(context) == 3);

    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_NO_CHANGES);
    CHECK(jushell_commit_context_current_revision(context) == 3);
    CHECK(jushell_commit_context_history_count(context) == 3);
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_retention_cleanup_failure_warns_without_reversing_commit(void)
{
    char parent_template[] = "/tmp/jushell-history-test-XXXXXX";
    char state_directory[1024];
    char current_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    struct cleanup_observation observation;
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
    memset(&observation, 0, sizeof(observation));
    (void)snprintf(
        observation.revisions_path,
        sizeof(observation.revisions_path),
        "%s/revisions",
        state_directory);
    configure(&config, state_directory, "{}");
    config.retention_limit = 1;
    config.finalize = make_revisions_read_only_after_second_publication;
    config.finalize_context = &observation;

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    CHECK(commit_description(context, "one"));
    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    result = jushell_commit_context_set_text(
        context, description, "two", strlen("two"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_commit_context_commit(context);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_result_warning_count(result) > 0);
    jushell_path_destroy(description);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_current_revision(context) == 2);
    CHECK(!jushell_commit_context_is_dirty(context));
    CHECK(description_equals(
        jushell_commit_context_candidate(context), "two"));
    CHECK(path_exists(current_path));
    CHECK(jushell_commit_context_history_count(context) == 2);
    CHECK(jushell_history_entry_revision_id(
              jushell_commit_context_history_entry(context, 0)) == 2);
    CHECK(jushell_history_entry_is_current(
              jushell_commit_context_history_entry(context, 0)));

    CHECK(chmod(observation.revisions_path, 0700) == 0);
    jushell_commit_context_close(context);

    configure(&config, state_directory, "{}");
    config.retention_limit = 1;
    result = NULL;
    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(context) == 2);
    CHECK(description_equals(
        jushell_commit_context_committed(context), "two"));
    jushell_result_destroy(result);
    jushell_commit_context_close(context);
    remove_state_directory(parent, state_directory);
}

static void
test_revision_component_reads_and_prunes_independently(void)
{
    char parent_template[] = "/tmp/jushell-revision-test-XXXXXX";
    char state_directory[1024];
    char first_revision_path[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_state_store *store;
    jushell_revision_history *history;
    jushell_tree *current;
    jushell_tree *previous;
    jushell_result *result = NULL;
    uint64_t current_id = 0;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        first_revision_path,
        sizeof(first_revision_path),
        "%s/revisions/00000000000000000001.json",
        state_directory);
    configure(&config, state_directory, "{}");

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    CHECK(commit_description(context, "one"));
    CHECK(commit_description(context, "two"));
    jushell_commit_context_close(context);

    result = NULL;
    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    if (store == NULL) {
        remove_state_directory(parent, state_directory);
        return;
    }

    result = NULL;
    current = jushell_revision_load_current(
        store, &history_root_schema, &current_id, &result);
    CHECK(current != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(current_id == 2);
    CHECK(description_equals(current, "two"));
    jushell_result_destroy(result);

    result = NULL;
    history = jushell_revision_history_load(store, current_id, &result);
    CHECK(history != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_revision_history_count(history) == 2);
    CHECK(jushell_revision_history_contains(history, 2));
    CHECK(jushell_revision_history_contains(history, 1));
    jushell_result_destroy(result);

    result = NULL;
    previous = jushell_revision_load(
        store,
        &history_root_schema,
        current,
        current_id,
        1,
        &result);
    CHECK(previous != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(description_equals(previous, "one"));
    jushell_result_destroy(result);

    result = jushell_revision_history_prune(history, store, 1);
    CHECK(result == NULL);
    CHECK(!path_exists(first_revision_path));

    jushell_tree_destroy(previous);
    jushell_revision_history_destroy(history);
    jushell_tree_destroy(current);
    jushell_state_store_close(store);
    remove_state_directory(parent, state_directory);
}

int
main(void)
{
    test_history_is_newest_first_and_preserves_metadata();
    test_default_retention_and_current_context_history_are_bounded();
    test_custom_retention_limit_is_honored();
    test_relative_and_absolute_rollback_persist_a_dirty_candidate();
    test_rollback_rejects_pruned_revision_without_changing_candidate();
    test_discard_restores_and_persists_clean_candidate();
    test_retention_cleanup_failure_warns_without_reversing_commit();
    test_revision_component_reads_and_prunes_independently();
    if (failures != 0) {
        fprintf(stderr, "%d history check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
