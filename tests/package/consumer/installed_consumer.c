#include <jushell/jushell.h>

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__,        \
                    __LINE__, #condition);                                 \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static const jushell_node_desc description_leaf = {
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

static const jushell_node_desc root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    &description_leaf,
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

static jushell_status
apply_configuration(void *context,
                    jushell_commit_context *commit,
                    const jushell_tree *candidate,
                    const jushell_tree *committed,
                    jushell_result *result)
{
    (void)context;
    (void)commit;
    (void)candidate;
    (void)committed;
    (void)result;
    return JUSHELL_STATUS_OK;
}

static jushell_io_status
read_no_lines(void *context, const char **bytes, size_t *length)
{
    (void)context;
    (void)bytes;
    (void)length;
    return JUSHELL_IO_EOF;
}

static bool
write_to_buffer(void *context, const char *bytes, size_t length)
{
    (void)context;
    (void)bytes;
    (void)length;
    return true;
}

static void
destroy_result(jushell_result *result)
{
    if (result != NULL && jushell_result_status(result) != JUSHELL_STATUS_OK) {
        fprintf(stderr, "result: %s\n", jushell_result_message(result));
    }
    jushell_result_destroy(result);
}

static void
test_installed_descriptor_rejection(void)
{
    jushell_node_desc bad_abi = root_schema;
    jushell_node_desc bad_size = root_schema;
    jushell_result *result;
    jushell_engine_config engine_config;
    jushell_engine *engine;

    bad_abi.abi_version = JUSHELL_ABI_VERSION + 1u;
    result = jushell_schema_validate(&bad_abi);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL);
    destroy_result(result);

    bad_size.struct_size = sizeof(uint32_t);
    result = jushell_schema_validate(&bad_size);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL);
    destroy_result(result);

    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION + 1u;
    engine_config.struct_size = sizeof(engine_config);
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine == NULL);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    destroy_result(result);

    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(uint32_t);
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine == NULL);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    destroy_result(result);
}

static void
run_direct_workflow(const char *state_directory)
{
    jushell_commit_config config;
    jushell_commit_context *commit;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *value;

    memset(&config, 0, sizeof(config));
    config.abi_version = JUSHELL_ABI_VERSION;
    config.struct_size = sizeof(config);
    config.state_directory = state_directory;
    config.schema = &root_schema;
    config.apply = apply_configuration;

    commit = jushell_commit_context_open(&config, &result);
    CHECK(commit != NULL);
    destroy_result(result);
    if (commit == NULL) {
        return;
    }

    description = jushell_path_create(
        "/description", strlen("/description"), &result);
    CHECK(description != NULL);
    destroy_result(result);
    result = jushell_commit_context_set_text(
        commit, description, "direct", strlen("direct"));
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    destroy_result(result);

    result = jushell_commit_context_commit(commit);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    destroy_result(result);
    CHECK(jushell_commit_context_current_revision(commit) == 1);

    value = jushell_tree_get(
        jushell_commit_context_committed(commit), description, NULL);
    CHECK(value != NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "direct") == 0);

    jushell_path_destroy(description);
    jushell_commit_context_close(commit);
}

static void
run_shell_workflow(const char *state_directory)
{
    const char *lines[] = {
        "configure",
        "set description shell",
        "commit",
        "exit",
    };
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_engine *engine;
    jushell_commit_context *commit;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *value;

    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &root_schema;
    commit_config.apply = apply_configuration;

    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;

    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    destroy_result(result);
    if (engine == NULL) {
        return;
    }

    result = jushell_engine_execute_batch(
        engine, lines, sizeof(lines) / sizeof(lines[0]));
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    destroy_result(result);

    commit = jushell_engine_commit_context(engine);
    CHECK(jushell_commit_context_current_revision(commit) == 1);
    description = jushell_path_create(
        "/description", strlen("/description"), NULL);
    CHECK(description != NULL);
    value = description == NULL
                ? NULL
                : jushell_tree_get(
                      jushell_commit_context_committed(commit),
                      description,
                      NULL);
    CHECK(value != NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "shell") == 0);
    jushell_path_destroy(description);
    jushell_engine_close(engine);
}

int
main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s <direct|shell> <state-directory>\n",
                argv[0]);
        return 2;
    }

    test_installed_descriptor_rejection();
    if (strcmp(argv[1], "direct") == 0) {
        run_direct_workflow(argv[2]);
    } else if (strcmp(argv[1], "shell") == 0) {
        run_shell_workflow(argv[2]);
    } else {
        fprintf(stderr, "unknown workflow: %s\n", argv[1]);
        return 2;
    }

    return failures == 0 ? 0 : 1;
}
