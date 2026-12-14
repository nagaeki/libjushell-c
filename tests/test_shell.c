#include <jushell/shell.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__,   \
                    #condition);                                               \
            ++failures;                                                        \
        }                                                                      \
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

static const jushell_node_desc interface_children[] = {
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
        NULL,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc interface_object = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "interface",
    JUSHELL_NODE_OBJECT,
    false,
    interface_children,
    sizeof(interface_children) / sizeof(interface_children[0]),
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

static const jushell_node_desc interface_map = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "interfaces",
    JUSHELL_NODE_MAP,
    false,
    NULL,
    0,
    &interface_object,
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

static const jushell_node_desc server_children[] = {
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
        NULL,
        NULL,
        NULL,
        NULL,
    },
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

static const jushell_node_desc server_object = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "server",
    JUSHELL_NODE_OBJECT,
    false,
    server_children,
    sizeof(server_children) / sizeof(server_children[0]),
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

static const jushell_node_desc server_list = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "servers",
    JUSHELL_NODE_LIST,
    false,
    NULL,
    0,
    NULL,
    &server_object,
    "name",
    0,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static const jushell_node_desc shell_root_children[] = {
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
    interface_map,
    server_list,
};

static const jushell_node_desc shell_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    shell_root_children,
    sizeof(shell_root_children) / sizeof(shell_root_children[0]),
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

static jushell_io_status read_no_lines(void *context, const char **bytes,
                                       size_t *length) {
    (void)context;
    (void)bytes;
    (void)length;
    return JUSHELL_IO_EOF;
}

static bool write_to_buffer(void *context, const char *bytes, size_t length) {
    (void)context;
    (void)bytes;
    (void)length;
    return true;
}

struct output_observation {
    char bytes[4096];
    size_t length;
};

static bool write_to_observation(void *context, const char *bytes,
                                 size_t length) {
    struct output_observation *observation = context;

    if (length > sizeof(observation->bytes) - observation->length) {
        return false;
    }
    memcpy(observation->bytes + observation->length, bytes, length);
    observation->length += length;
    observation->bytes[observation->length] = '\0';
    return true;
}

struct shell_lifecycle_observation {
    unsigned apply_calls;
    unsigned finalize_calls;
    unsigned recovery_calls;
    bool fail_apply_once;
    bool ambiguous_apply_once;
    bool fail_finalize_once;
};

static jushell_status
validate_lifecycle_candidate(void *context,
                             const jushell_tree *candidate,
                             const jushell_tree *committed,
                             jushell_result *result) {
    struct shell_lifecycle_observation *observation = context;
    jushell_path *path;
    const jushell_value *value;
    bool invalid;

    (void)committed;
    path = jushell_path_create("/description", strlen("/description"), NULL);
    value = path == NULL ? NULL : jushell_tree_get(candidate, path, NULL);
    invalid =
        value != NULL &&
        strcmp(jushell_value_as_string(value, NULL), "invalid") == 0;
    jushell_path_destroy(path);
    if (invalid) {
        observation->fail_apply_once = true;
        jushell_result_fail(result, JUSHELL_STATUS_VALIDATION_FAILED,
                            "description is invalid");
        return JUSHELL_STATUS_VALIDATION_FAILED;
    }
    return JUSHELL_STATUS_OK;
}

static jushell_status
apply_lifecycle_candidate(void *context, jushell_commit_context *commit,
                          const jushell_tree *candidate,
                          const jushell_tree *committed,
                          jushell_result *result) {
    struct shell_lifecycle_observation *observation = context;

    (void)commit;
    (void)candidate;
    (void)committed;
    ++observation->apply_calls;
    if (observation->fail_apply_once) {
        observation->fail_apply_once = false;
        observation->fail_finalize_once = true;
        jushell_result_fail(result, JUSHELL_STATUS_INVALID_VALUE,
                            "consumer apply failed");
        return JUSHELL_STATUS_INVALID_VALUE;
    }
    if (observation->ambiguous_apply_once) {
        observation->ambiguous_apply_once = false;
        jushell_result_fail(result, JUSHELL_STATUS_IO_ERROR,
                            "consumer apply outcome is ambiguous");
        return JUSHELL_STATUS_RECOVERY_REQUIRED;
    }
    return JUSHELL_STATUS_OK;
}

static jushell_status
finalize_lifecycle_commit(void *context, jushell_commit_context *commit,
                          uint64_t revision_id, jushell_result *result) {
    struct shell_lifecycle_observation *observation = context;

    (void)commit;
    (void)revision_id;
    ++observation->finalize_calls;
    if (observation->fail_finalize_once) {
        observation->fail_finalize_once = false;
        jushell_result_fail(result, JUSHELL_STATUS_INVALID_VALUE,
                            "consumer finalize failed");
        return JUSHELL_STATUS_INVALID_VALUE;
    }
    return JUSHELL_STATUS_OK;
}

static jushell_status
recover_lifecycle_commit(void *context, jushell_commit_context *commit,
                         const jushell_pending_commit *pending,
                         jushell_recovery_decision *decision,
                         jushell_result *result) {
    struct shell_lifecycle_observation *observation = context;
    uint64_t prior = jushell_pending_commit_prior_revision(pending);
    uint64_t proposed = jushell_pending_commit_proposed_revision(pending);

    (void)commit;
    (void)result;
    ++observation->recovery_calls;
    if (observation->recovery_calls == 1) {
        CHECK(prior == 1);
        CHECK(proposed == 2);
        observation->ambiguous_apply_once = true;
    } else {
        CHECK(prior == 2);
        CHECK(proposed == 3);
    }
    CHECK(jushell_pending_commit_prior_configuration(pending) != NULL);
    CHECK(jushell_pending_commit_proposed_configuration(pending) != NULL);
    *decision = JUSHELL_RECOVERY_ACCEPT_NEW;
    return JUSHELL_STATUS_OK;
}

static char *render_tree_marker(void *context, const jushell_tree *tree,
                                const jushell_path *root,
                                jushell_render_style style, size_t *length,
                                jushell_result **result) {
    char *rendered = malloc(3);

    (void)context;
    (void)tree;
    (void)root;
    (void)style;
    (void)result;
    if (rendered != NULL) {
        memcpy(rendered, "T\n", 2);
        rendered[2] = '\0';
    }
    *length = 2;
    return rendered;
}

static char *render_history_marker(void *context,
                                   const jushell_revision_history *history,
                                   size_t *length, jushell_result **result) {
    char *rendered = malloc(3);

    (void)context;
    (void)history;
    (void)result;
    if (rendered != NULL) {
        memcpy(rendered, "H\n", 2);
        rendered[2] = '\0';
    }
    *length = 2;
    return rendered;
}

static char *render_result_marker(void *context,
                                  const jushell_result *structured_result,
                                  size_t *length, jushell_result **result) {
    char *rendered = malloc(3);

    (void)context;
    (void)structured_result;
    (void)result;
    if (rendered != NULL) {
        memcpy(rendered, "E\n", 2);
        rendered[2] = '\0';
    }
    *length = 2;
    return rendered;
}

struct result_render_observation {
    unsigned calls;
    jushell_status status;
    char path[128];
    char warning[128];
};

static char *render_observed_result(void *context,
                                    const jushell_result *structured_result,
                                    size_t *length,
                                    jushell_result **result) {
    struct result_render_observation *observation = context;
    const char *path = jushell_result_path(structured_result);
    const char *warning = jushell_result_warning(structured_result, 0);
    char *rendered = malloc(3);

    (void)result;
    observation->calls++;
    observation->status = jushell_result_status(structured_result);
    if (path != NULL) {
        (void)snprintf(observation->path, sizeof(observation->path), "%s",
                       path);
    }
    if (warning != NULL) {
        (void)snprintf(observation->warning, sizeof(observation->warning),
                       "%s", warning);
    }
    if (rendered != NULL) {
        memcpy(rendered, "W\n", 2);
        rendered[2] = '\0';
    }
    *length = 2;
    return rendered;
}

static jushell_status report_custom_warning(void *context,
                                            jushell_engine *engine,
                                            int argc,
                                            const char *const *argv,
                                            jushell_result *result) {
    unsigned *calls = context;

    (void)engine;
    (void)argv;
    ++*calls;
    CHECK(argc == 0);
    CHECK(jushell_result_add_warning(result, "extension warning"));
    CHECK(jushell_result_set_path(result, "/diagnostics"));
    return JUSHELL_STATUS_OK;
}

static jushell_status reject_custom_command(void *context,
                                            jushell_engine *engine,
                                            int argc,
                                            const char *const *argv,
                                            jushell_result *result) {
    unsigned *calls = context;

    (void)engine;
    ++*calls;
    CHECK(argc == 1);
    CHECK(strcmp(argv[0], "request") == 0);
    jushell_result_fail(result, JUSHELL_STATUS_INVALID_VALUE,
                        "extension rejected request");
    CHECK(jushell_result_set_path(result, "/extension/request"));
    CHECK(jushell_result_add_warning(result, "request was not applied"));
    return JUSHELL_STATUS_INVALID_VALUE;
}

struct input_observation {
    const char *const *lines;
    size_t count;
    size_t index;
};

static jushell_io_status read_scripted_line(void *context, const char **bytes,
                                            size_t *length) {
    struct input_observation *observation = context;

    if (observation->index == observation->count) {
        *bytes = NULL;
        *length = 0;
        return JUSHELL_IO_EOF;
    }
    *bytes = observation->lines[observation->index++];
    *length = strlen(*bytes);
    return JUSHELL_IO_LINE;
}

static void remove_state_directory(const char *path) {
    DIR *directory = opendir(path);

    if (directory != NULL) {
        struct dirent *entry;

        while ((entry = readdir(directory)) != NULL) {
            char child[1024];

            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            (void)snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
            (void)unlink(child);
        }
        (void)closedir(directory);
    }
    (void)rmdir(path);
}

static jushell_status
open_commit_in_child(const jushell_commit_config *config) {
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

static void test_engine_open_validates_config_and_starts_operational(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &empty_root_schema;

    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.read_context = NULL;
    engine_config.write = write_to_buffer;
    engine_config.write_context = NULL;

    engine_config.abi_version = JUSHELL_ABI_VERSION + 1;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    result = NULL;

    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config) - 1;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    result = NULL;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.write = NULL;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    result = NULL;
    engine_config.write = write_to_buffer;
    engine_config.read_line = NULL;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    result = NULL;
    engine_config.read_line = read_no_lines;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_OPERATIONAL);
    CHECK(jushell_path_segment_count(jushell_engine_working_path(engine)) == 0);
    CHECK(jushell_engine_commit_context(engine) != NULL);
    jushell_result_destroy(result);
    result = jushell_engine_recover(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_NO_CHANGES);
    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

struct token_observation {
    unsigned calls;
    int argc;
    char argv[12][128];
};

static jushell_status record_tokens(void *context, jushell_engine *engine,
                                    int argc, const char *const *argv,
                                    jushell_result *result) {
    struct token_observation *observation = context;

    (void)engine;
    (void)result;
    observation->calls++;
    observation->argc = argc;
    for (int i = 0; i < argc && i < 12; ++i) {
        (void)snprintf(observation->argv[i], sizeof(observation->argv[i]), "%s",
                       argv[i]);
    }
    return JUSHELL_STATUS_OK;
}

static jushell_status propagate_result(jushell_result *target,
                                       const jushell_result *source) {
    jushell_status status = jushell_result_status(source);

    jushell_result_fail(target, status, jushell_result_message(source));
    CHECK(jushell_result_set_path(target, jushell_result_path(source)));
    for (size_t i = 0; i < jushell_result_warning_count(source); ++i) {
        CHECK(jushell_result_add_warning(
            target, jushell_result_warning(source, i)));
    }
    return status;
}

static jushell_status set_mtu_from_custom_command(
    void *context, jushell_engine *engine, int argc,
    const char *const *argv, jushell_result *result) {
    unsigned *calls = context;
    jushell_path *path = NULL;
    jushell_result *path_result = NULL;
    jushell_result *mutation;
    jushell_status status;

    ++*calls;
    if (argc != 1) {
        jushell_result_fail(result, JUSHELL_STATUS_INVALID_COMMAND,
                            "set-mtu requires one value");
        return JUSHELL_STATUS_INVALID_COMMAND;
    }
    path = jushell_path_create("/interfaces/wan/mtu",
                               strlen("/interfaces/wan/mtu"), &path_result);
    if (path == NULL) {
        status = propagate_result(result, path_result);
        jushell_result_destroy(path_result);
        return status;
    }
    jushell_result_destroy(path_result);
    mutation = jushell_commit_context_set_text(
        jushell_engine_commit_context(engine), path, argv[0], strlen(argv[0]));
    status = propagate_result(result, mutation);
    jushell_result_destroy(mutation);
    jushell_path_destroy(path);
    return status;
}

static void test_line_tokenization_handles_quotes_escapes_and_adjacency(void) {
    static const char *const token_path[] = {"tokens"};
    static const char *const shadow_show_path[] = {"show"};
    static const jushell_custom_command_desc token_command_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        token_path,
        1,
        "record tokens",
        record_tokens,
        NULL,
    };
    static const jushell_custom_command_desc shadow_show_command = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        shadow_show_path,
        1,
        "must not override show",
        record_tokens,
        NULL,
    };
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_custom_command_desc commands[2];
    struct token_observation observation;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&observation, 0, sizeof(observation));
    commands[0] = token_command_template;
    commands[0].context = &observation;
    commands[1] = shadow_show_command;
    commands[1].context = &observation;
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &empty_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine_config.operational_commands = commands;
    engine_config.operational_command_count = 2;

    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(
        engine,
        "tokens plain \"two words\" 'three words' four\\ five "
        "\"quote\\\"slash\" \"double\\q\" pre\"middle\"post \"\" "
        "caf\xc3\xa9",
        strlen("tokens plain \"two words\" 'three words' four\\ five "
               "\"quote\\\"slash\" \"double\\q\" pre\"middle\"post \"\" "
               "caf\xc3\xa9"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(observation.calls == 1);
    CHECK(observation.argc == 9);
    CHECK(strcmp(observation.argv[0], "plain") == 0);
    CHECK(strcmp(observation.argv[1], "two words") == 0);
    CHECK(strcmp(observation.argv[2], "three words") == 0);
    CHECK(strcmp(observation.argv[3], "four five") == 0);
    CHECK(strcmp(observation.argv[4], "quote\"slash") == 0);
    CHECK(strcmp(observation.argv[5], "double\\q") == 0);
    CHECK(strcmp(observation.argv[6], "premiddlepost") == 0);
    CHECK(strcmp(observation.argv[7], "") == 0);
    CHECK(strcmp(observation.argv[8], "caf\xc3\xa9") == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "show", strlen("show"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(observation.calls == 1);

    jushell_result_destroy(result);
    jushell_engine_close(engine);
    result = NULL;
    commands[0].abi_version = JUSHELL_ABI_VERSION + 1;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void
test_custom_commands_are_mode_specific_and_core_names_are_reserved(void) {
    static const char *const nested_path[] = {"nested", "command"};
    static const char *const show_path[] = {"show"};
    static const char *const commit_path[] = {"commit"};
    static const jushell_custom_command_desc command_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        nested_path,
        2,
        "record nested arguments",
        record_tokens,
        NULL,
    };
    static const jushell_custom_command_desc show_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        show_path,
        1,
        "must not override show",
        record_tokens,
        NULL,
    };
    static const jushell_custom_command_desc commit_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        commit_path,
        1,
        "must not override commit",
        record_tokens,
        NULL,
    };
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_custom_command_desc operational_commands[2];
    jushell_custom_command_desc configuration_commands[2];
    struct token_observation operational;
    struct token_observation configuration;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&operational, 0, sizeof(operational));
    memset(&configuration, 0, sizeof(configuration));
    operational_commands[0] = command_template;
    operational_commands[0].context = &operational;
    operational_commands[1] = show_template;
    operational_commands[1].context = &operational;
    configuration_commands[0] = command_template;
    configuration_commands[0].context = &configuration;
    configuration_commands[1] = commit_template;
    configuration_commands[1].context = &configuration;
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &empty_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine_config.operational_commands = operational_commands;
    engine_config.operational_command_count = 2;
    engine_config.configuration_commands = configuration_commands;
    engine_config.configuration_command_count = 2;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(
        engine, "nested command alpha \"two words\" ''",
        strlen("nested command alpha \"two words\" ''"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(operational.calls == 1);
    CHECK(configuration.calls == 0);
    CHECK(operational.argc == 3);
    CHECK(strcmp(operational.argv[0], "alpha") == 0);
    CHECK(strcmp(operational.argv[1], "two words") == 0);
    CHECK(strcmp(operational.argv[2], "") == 0);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(
        engine, "nested commander alpha", strlen("nested commander alpha"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    CHECK(operational.calls == 1);
    CHECK(configuration.calls == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "show", strlen("show"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(operational.calls == 1);
    jushell_result_destroy(result);
    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(
        engine, "nested command beta", strlen("nested command beta"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(operational.calls == 1);
    CHECK(configuration.calls == 1);
    CHECK(configuration.argc == 1);
    CHECK(strcmp(configuration.argv[0], "beta") == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "commit", strlen("commit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_NO_CHANGES);
    CHECK(configuration.calls == 1);
    jushell_result_destroy(result);

    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_custom_command_safe_mutations_persist_and_validate(void) {
    static const char *const set_mtu_path[] = {"extension", "set-mtu"};
    static const jushell_custom_command_desc set_mtu_command_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        set_mtu_path,
        2,
        "set the wan MTU through the safe mutation API",
        set_mtu_from_custom_command,
        NULL,
    };
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_custom_command_desc set_mtu_command;
    unsigned callback_calls = 0;
    jushell_engine *engine;
    jushell_result *result = NULL;
    jushell_path *mtu_path;
    const jushell_value *value;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    set_mtu_command = set_mtu_command_template;
    set_mtu_command.context = &callback_calls;
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine_config.configuration_commands = &set_mtu_command;
    engine_config.configuration_command_count = 1;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);
    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(
        engine, "extension set-mtu 1500", strlen("extension set-mtu 1500"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(callback_calls == 1);
    CHECK(jushell_commit_context_is_dirty(
        jushell_engine_commit_context(engine)));
    mtu_path = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        mtu_path, &result);
    CHECK(value != NULL && jushell_value_as_uint64(value) == 1500);
    jushell_path_destroy(mtu_path);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(
        engine, "extension set-mtu nope", strlen("extension set-mtu nope"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_path(result) != NULL &&
          strcmp(jushell_result_path(result), "/interfaces/wan/mtu") == 0);
    CHECK(callback_calls == 2);
    mtu_path = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        mtu_path, &result);
    CHECK(value != NULL && jushell_value_as_uint64(value) == 1500);
    jushell_path_destroy(mtu_path);
    jushell_result_destroy(result);

    jushell_engine_close(engine);
    result = NULL;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);
    CHECK(jushell_commit_context_is_dirty(
        jushell_engine_commit_context(engine)));
    mtu_path = jushell_path_create(
        "/interfaces/wan/mtu", strlen("/interfaces/wan/mtu"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        mtu_path, &result);
    CHECK(value != NULL && jushell_value_as_uint64(value) == 1500);

    jushell_path_destroy(mtu_path);
    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_custom_command_failure_uses_structured_result(void) {
    static const char *const reject_path[] = {"extension", "reject"};
    static const jushell_custom_command_desc reject_command_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        reject_path,
        2,
        "reject a custom operation",
        reject_custom_command,
        NULL,
    };
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_custom_command_desc reject_command;
    unsigned callback_calls = 0;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    reject_command = reject_command_template;
    reject_command.context = &callback_calls;
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &empty_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine_config.operational_commands = &reject_command;
    engine_config.operational_command_count = 1;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(
        engine, "extension reject request",
        strlen("extension reject request"));
    CHECK(callback_calls == 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL &&
          strcmp(jushell_result_message(result),
                 "extension rejected request") == 0);
    CHECK(jushell_result_path(result) != NULL &&
          strcmp(jushell_result_path(result), "/extension/request") == 0);
    CHECK(jushell_result_warning_count(result) == 1);
    CHECK(jushell_result_warning(result, 0) != NULL &&
          strcmp(jushell_result_warning(result, 0),
                 "request was not applied") == 0);

    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_line_parser_rejects_malformed_or_unsupported_syntax(void) {
    static const char *const token_path[] = {"tokens"};
    static const jushell_custom_command_desc token_command_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        token_path,
        1,
        "record tokens",
        record_tokens,
        NULL,
    };
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_custom_command_desc token_command;
    struct token_observation observation;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&observation, 0, sizeof(observation));
    token_command = token_command_template;
    token_command.context = &observation;
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &empty_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine_config.operational_commands = &token_command;
    engine_config.operational_command_count = 1;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "tokens 'unterminated",
                                         strlen("tokens 'unterminated"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "tokens \"unterminated",
                                         strlen("tokens \"unterminated"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "tokens trailing\\",
                                         strlen("tokens trailing\\"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "tokens first\nsecond",
                                         strlen("tokens first\nsecond"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "tokens first | second",
                                         strlen("tokens first | second"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    CHECK(observation.calls == 0);

    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_configure_edit_up_and_top_preserve_working_path_rules(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_engine *engine;
    jushell_result *result = NULL;
    jushell_path *wan = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "up", strlen("up"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_OPERATIONAL);
    CHECK(jushell_path_segment_count(jushell_engine_working_path(engine)) == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "top", strlen("top"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_OPERATIONAL);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "configure nowhere",
                                         strlen("configure nowhere"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_PATH);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_OPERATIONAL);
    CHECK(jushell_path_segment_count(jushell_engine_working_path(engine)) == 0);
    jushell_result_destroy(result);
    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_CONFIGURATION);
    CHECK(strcmp(jushell_path_text(jushell_engine_working_path(engine)), "/") ==
          0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "up", strlen("up"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_PATH);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_CONFIGURATION);
    CHECK(jushell_path_segment_count(jushell_engine_working_path(engine)) == 0);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "edit interfaces wan",
                                         strlen("edit interfaces wan"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(jushell_path_text(jushell_engine_working_path(engine)),
                 "/interfaces/wan") == 0);
    wan = jushell_path_create("/interfaces/wan", strlen("/interfaces/wan"),
                              &result);
    CHECK(jushell_tree_contains(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        wan));
    jushell_path_destroy(wan);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "exit", strlen("exit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_CONFIGURATION);
    CHECK(strcmp(jushell_path_text(jushell_engine_working_path(engine)),
                 "/interfaces") == 0);
    jushell_result_destroy(result);
    result =
        jushell_engine_execute_line(engine, "edit wan", strlen("edit wan"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "up", strlen("up"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(jushell_path_text(jushell_engine_working_path(engine)),
                 "/interfaces") == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "top", strlen("top"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_path_segment_count(jushell_engine_working_path(engine)) == 0);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "exit", strlen("exit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_OPERATIONAL);
    jushell_result_destroy(result);
    jushell_engine_close(engine);

    result = NULL;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "configure interfaces wan",
                                         strlen("configure interfaces wan"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(jushell_path_text(jushell_engine_working_path(engine)),
                 "/interfaces/wan") == 0);
    wan = jushell_path_create("/interfaces/wan", strlen("/interfaces/wan"),
                              &result);
    CHECK(jushell_tree_contains(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        wan));

    jushell_path_destroy(wan);
    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_set_and_delete_persist_candidate_mutations(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_engine *engine;
    jushell_result *result = NULL;
    jushell_path *path;
    const jushell_value *value;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "set interfaces wan mtu 1500",
                                         strlen("set interfaces wan mtu 1500"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result =
        jushell_engine_execute_line(engine, "set description 'edge router'",
                                    strlen("set description 'edge router'"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "set servers api name api",
                                         strlen("set servers api name api"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "set servers api port 8080",
                                         strlen("set servers api port 8080"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "set interfaces wan mtu nope",
                                         strlen("set interfaces wan mtu nope"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(strcmp(jushell_result_path(result), "/interfaces/wan/mtu") == 0);
    jushell_result_destroy(result);
    path = jushell_path_create("/interfaces/wan/mtu",
                               strlen("/interfaces/wan/mtu"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        path, &result);
    CHECK(value != NULL && jushell_value_as_uint64(value) == 1500);
    jushell_path_destroy(path);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "delete description",
                                         strlen("delete description"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "delete servers api",
                                         strlen("delete servers api"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "delete servers api",
                                         strlen("delete servers api"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_PATH);
    jushell_result_destroy(result);
    jushell_engine_close(engine);

    result = NULL;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);
    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    path = jushell_path_create("/interfaces/wan/mtu",
                               strlen("/interfaces/wan/mtu"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        path, &result);
    CHECK(value != NULL && jushell_value_as_uint64(value) == 1500);
    jushell_path_destroy(path);
    jushell_result_destroy(result);
    path = jushell_path_create("/description", strlen("/description"), &result);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        path));
    jushell_path_destroy(path);
    jushell_result_destroy(result);

    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_show_uses_mode_tree_and_host_output(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    struct output_observation output;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&output, 0, sizeof(output));
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_observation;
    engine_config.write_context = &output;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "set interfaces wan mtu 1500",
                                         strlen("set interfaces wan mtu 1500"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(
        engine, "show interfaces wan | display set",
        strlen("show interfaces wan | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "set interfaces wan mtu 1500\n") == 0);
    jushell_result_destroy(result);

    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "edit interfaces wan",
                                         strlen("edit interfaces wan"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "show", strlen("show"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strncmp(output.bytes, "[edit /interfaces/wan]\n",
                  strlen("[edit /interfaces/wan]\n")) == 0);
    CHECK(strstr(output.bytes, "mtu 1500;") != NULL);
    jushell_result_destroy(result);

    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "show history | display set",
                                         strlen("show history | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_COMMAND);
    CHECK(output.length == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "top", strlen("top"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "exit", strlen("exit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "show | display set",
                                         strlen("show | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(output.length == 0);

    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_engine_uses_configured_renderer_overrides(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    static const char *const lines[] = {"bogus"};
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    struct input_observation input;
    struct output_observation output;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&input, 0, sizeof(input));
    input.lines = lines;
    input.count = sizeof(lines) / sizeof(lines[0]);
    memset(&output, 0, sizeof(output));
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &empty_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_scripted_line;
    engine_config.read_context = &input;
    engine_config.write = write_to_observation;
    engine_config.write_context = &output;
    engine_config.tree_renderer = render_tree_marker;
    engine_config.history_renderer = render_history_marker;
    engine_config.result_renderer = render_result_marker;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "show", strlen("show"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "T\n") == 0);
    jushell_result_destroy(result);
    output.length = 0;
    output.bytes[0] = '\0';
    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "show history",
                                         strlen("show history"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "H\n") == 0);
    jushell_result_destroy(result);
    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_run(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "# E\n# ") == 0);

    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void
test_run_renders_successful_custom_warnings_through_result_renderer(void) {
    static const char *const diagnostic_path[] = {"diagnose"};
    static const char *const lines[] = {"diagnose"};
    static const jushell_custom_command_desc diagnostic_command_template = {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_custom_command_desc),
        diagnostic_path,
        1,
        "report an extension warning",
        report_custom_warning,
        NULL,
    };
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_custom_command_desc diagnostic_command;
    struct input_observation input;
    struct output_observation output;
    struct result_render_observation rendered_result;
    unsigned callback_calls = 0;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&input, 0, sizeof(input));
    input.lines = lines;
    input.count = sizeof(lines) / sizeof(lines[0]);
    memset(&output, 0, sizeof(output));
    memset(&rendered_result, 0, sizeof(rendered_result));
    diagnostic_command = diagnostic_command_template;
    diagnostic_command.context = &callback_calls;
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &empty_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_scripted_line;
    engine_config.read_context = &input;
    engine_config.write = write_to_observation;
    engine_config.write_context = &output;
    engine_config.operational_commands = &diagnostic_command;
    engine_config.operational_command_count = 1;
    engine_config.result_renderer = render_observed_result;
    engine_config.result_renderer_context = &rendered_result;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_run(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(callback_calls == 1);
    CHECK(rendered_result.calls == 1);
    CHECK(rendered_result.status == JUSHELL_STATUS_OK);
    CHECK(strcmp(rendered_result.path, "/diagnostics") == 0);
    CHECK(strcmp(rendered_result.warning, "extension warning") == 0);
    CHECK(strcmp(output.bytes, "> W\n> ") == 0);

    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_batch_stops_at_first_failure_and_keeps_prior_edits(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    static const char *const lines[] = {
        "configure",
        "",
        "set interfaces wan mtu 1500",
        "set interfaces wan mtu nope",
        "set description should-not-run",
    };
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    jushell_engine *engine;
    jushell_result *result = NULL;
    jushell_path *path;
    const jushell_value *value;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_buffer;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_execute_batch(engine, lines,
                                          sizeof(lines) / sizeof(lines[0]));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(strcmp(jushell_result_path(result), "/interfaces/wan/mtu") == 0);
    jushell_result_destroy(result);
    path = jushell_path_create("/interfaces/wan/mtu",
                               strlen("/interfaces/wan/mtu"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        path, &result);
    CHECK(value != NULL && jushell_value_as_uint64(value) == 1500);
    jushell_path_destroy(path);
    jushell_result_destroy(result);
    path = jushell_path_create("/description", strlen("/description"), &result);
    CHECK(!jushell_tree_contains(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        path));
    jushell_path_destroy(path);
    jushell_result_destroy(result);

    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_run_uses_host_lines_and_output_with_mode_prompts(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    static const char *const lines[] = {
        "configure",
        "set description 'host supplied'",
        "show description | display set",
        "exit",
        "exit",
    };
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    struct input_observation input;
    struct output_observation output;
    jushell_engine *engine;
    jushell_result *result = NULL;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&input, 0, sizeof(input));
    input.lines = lines;
    input.count = sizeof(lines) / sizeof(lines[0]);
    memset(&output, 0, sizeof(output));
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_scripted_line;
    engine_config.read_context = &input;
    engine_config.write = write_to_observation;
    engine_config.write_context = &output;
    engine_config.operational_prompt = "ops> ";
    engine_config.configuration_prompt = "cfg> ";
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_run(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_is_finished(engine));
    CHECK(input.index == sizeof(lines) / sizeof(lines[0]));
    CHECK(strcmp(output.bytes,
                 "ops> cfg> cfg> set description \"host supplied\"\n"
                 "cfg> ops> ") == 0);

    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_commit_history_rollback_and_discard_use_commit_context(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    struct output_observation output;
    jushell_engine *engine;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *value;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&output, 0, sizeof(output));
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_no_lines;
    engine_config.write = write_to_observation;
    engine_config.write_context = &output;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);

    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "set description one",
                                         strlen("set description one"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "commit", strlen("commit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(
              jushell_engine_commit_context(engine)) == 1);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "exit", strlen("exit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "show | display set",
                                         strlen("show | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "set description \"one\"\n") == 0);
    jushell_result_destroy(result);

    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "show history",
                                         strlen("show history"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strstr(output.bytes, "* id=1 ") != NULL);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "set description two",
                                         strlen("set description two"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "commit", strlen("commit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(
              jushell_engine_commit_context(engine)) == 2);
    jushell_result_destroy(result);

    result =
        jushell_engine_execute_line(engine, "rollback 1", strlen("rollback 1"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    description =
        jushell_path_create("/description", strlen("/description"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        description, &result);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "one") == 0);
    CHECK(jushell_commit_context_current_revision(
              jushell_engine_commit_context(engine)) == 2);
    jushell_path_destroy(description);
    jushell_result_destroy(result);

    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "show | display set",
                                         strlen("show | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "set description \"one\"\n") == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "discard", strlen("discard"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    description =
        jushell_path_create("/description", strlen("/description"), &result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        description, &result);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "two") == 0);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "rollback id 1",
                                         strlen("rollback id 1"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    value = jushell_tree_get(
        jushell_commit_context_candidate(jushell_engine_commit_context(engine)),
        description, &result);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "one") == 0);

    jushell_path_destroy(description);
    jushell_result_destroy(result);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

static void test_shell_commit_and_revision_workflow_reopens(void) {
    char parent_template[] = "/tmp/jushell-shell-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    static const char *const host_lines_before_recovery[] = {
        "configure",
        "set description one",
        "commit",
        "commit",
        "set description invalid",
        "commit",
        "set description two",
        "commit",
        "commit",
    };
    static const char *const host_lines_after_recovery[] = {
        "set description three",
        "commit",
        "set description blocked",
        "show | display set",
    };
    jushell_commit_config commit_config;
    jushell_engine_config engine_config;
    struct shell_lifecycle_observation observation;
    struct input_observation input;
    struct output_observation output;
    jushell_engine *engine;
    jushell_commit_context *commit;
    jushell_result *result = NULL;
    jushell_path *description;
    const jushell_value *value;

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    memset(&observation, 0, sizeof(observation));
    memset(&input, 0, sizeof(input));
    input.lines = host_lines_before_recovery;
    input.count =
        sizeof(host_lines_before_recovery) /
        sizeof(host_lines_before_recovery[0]);
    memset(&output, 0, sizeof(output));
    (void)snprintf(state_directory, sizeof(state_directory), "%s/state",
                   parent);
    memset(&commit_config, 0, sizeof(commit_config));
    commit_config.abi_version = JUSHELL_ABI_VERSION;
    commit_config.struct_size = sizeof(commit_config);
    commit_config.state_directory = state_directory;
    commit_config.schema = &shell_root_schema;
    commit_config.candidate_validator = validate_lifecycle_candidate;
    commit_config.candidate_validator_context = &observation;
    commit_config.apply = apply_lifecycle_candidate;
    commit_config.apply_context = &observation;
    commit_config.finalize = finalize_lifecycle_commit;
    commit_config.finalize_context = &observation;
    commit_config.recovery = recover_lifecycle_commit;
    commit_config.recovery_context = &observation;
    memset(&engine_config, 0, sizeof(engine_config));
    engine_config.abi_version = JUSHELL_ABI_VERSION;
    engine_config.struct_size = sizeof(engine_config);
    engine_config.commit = &commit_config;
    engine_config.read_line = read_scripted_line;
    engine_config.read_context = &input;
    engine_config.write = write_to_observation;
    engine_config.write_context = &output;

    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    jushell_result_destroy(result);
    result = jushell_engine_run(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(input.index == input.count);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_CONFIGURATION);
    CHECK(strstr(output.bytes, "status: validation-failed") != NULL);
    CHECK(strstr(output.bytes, "status: apply-failed") != NULL);
    CHECK(strstr(output.bytes, "status: recovery-required") != NULL);
    commit = jushell_engine_commit_context(engine);
    CHECK(commit != NULL);
    CHECK(jushell_commit_context_recovery_required(commit));
    CHECK(observation.apply_calls == 3);
    CHECK(observation.finalize_calls == 2);
    CHECK(observation.recovery_calls == 0);
    jushell_result_destroy(result);

    result = jushell_engine_recover(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!jushell_commit_context_recovery_required(commit));
    CHECK(jushell_commit_context_current_revision(commit) == 2);
    CHECK(observation.recovery_calls == 1);
    jushell_result_destroy(result);

    memset(&input, 0, sizeof(input));
    input.lines = host_lines_after_recovery;
    input.count =
        sizeof(host_lines_after_recovery) /
        sizeof(host_lines_after_recovery[0]);
    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_run(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(input.index == input.count);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_CONFIGURATION);
    CHECK(strstr(output.bytes, "status: recovery-required") != NULL);
    CHECK(jushell_commit_context_recovery_required(commit));
    CHECK(observation.apply_calls == 4);
    CHECK(observation.finalize_calls == 2);
    CHECK(observation.recovery_calls == 1);
    description =
        jushell_path_create("/description", strlen("/description"), NULL);
    value = jushell_tree_get(jushell_commit_context_candidate(commit),
                             description, NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "three") == 0);
    jushell_result_destroy(result);

    result = jushell_engine_recover(engine);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!jushell_commit_context_recovery_required(commit));
    CHECK(jushell_commit_context_current_revision(commit) == 3);
    CHECK(observation.recovery_calls == 2);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "commit", strlen("commit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_NO_CHANGES);
    jushell_result_destroy(result);

    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(
        engine, "show description | display set",
        strlen("show description | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "set description \"three\"\n") == 0);
    jushell_result_destroy(result);

    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(
        engine, "show /description", strlen("show /description"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "[edit /]\ndescription \"three\";\n") == 0);
    jushell_result_destroy(result);

    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "show history",
                                         strlen("show history"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strstr(output.bytes, "* id=3 ") != NULL);
    CHECK(strstr(output.bytes, "  id=2 ") != NULL);
    CHECK(strstr(output.bytes, "  id=1 ") != NULL);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "rollback 2",
                                         strlen("rollback 2"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(commit) == 3);
    CHECK(jushell_commit_context_is_dirty(commit));
    value = jushell_tree_get(
        jushell_commit_context_candidate(commit), description, NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "one") == 0);
    value = jushell_tree_get(
        jushell_commit_context_committed(commit), description, NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "three") == 0);
    jushell_result_destroy(result);

    result =
        jushell_engine_execute_line(engine, "discard", strlen("discard"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!jushell_commit_context_is_dirty(commit));
    value = jushell_tree_get(
        jushell_commit_context_candidate(commit), description, NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "three") == 0);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "rollback id 1",
                                         strlen("rollback id 1"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_commit_context_current_revision(commit) == 3);
    CHECK(jushell_commit_context_is_dirty(commit));
    value = jushell_tree_get(
        jushell_commit_context_candidate(commit), description, NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "one") == 0);
    value = jushell_tree_get(
        jushell_commit_context_committed(commit), description, NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "three") == 0);
    jushell_result_destroy(result);

    result = jushell_engine_execute_line(engine, "exit", strlen("exit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_OPERATIONAL);
    CHECK(jushell_commit_context_is_dirty(commit));
    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "show | display set",
                                         strlen("show | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "set description \"three\"\n") == 0);
    CHECK(jushell_commit_context_is_dirty(commit));
    jushell_result_destroy(result);

    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "set description draft",
                                         strlen("set description draft"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "exit", strlen("exit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_mode(engine) == JUSHELL_MODE_OPERATIONAL);
    CHECK(jushell_commit_context_is_dirty(commit));
    jushell_result_destroy(result);
    result = jushell_engine_execute_line(engine, "exit", strlen("exit"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_engine_is_finished(engine));
    CHECK(jushell_commit_context_is_dirty(commit));
    jushell_result_destroy(result);

    CHECK(open_commit_in_child(&commit_config) ==
          JUSHELL_STATUS_STATE_LOCKED);
    jushell_engine_close(engine);
    CHECK(open_commit_in_child(&commit_config) == JUSHELL_STATUS_OK);

    result = NULL;
    engine = jushell_engine_open(&engine_config, &result);
    CHECK(engine != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    commit = jushell_engine_commit_context(engine);
    CHECK(jushell_commit_context_current_revision(commit) == 3);
    CHECK(jushell_commit_context_is_dirty(commit));
    value = jushell_tree_get(
        jushell_commit_context_candidate(commit), description, NULL);
    CHECK(value != NULL &&
          strcmp(jushell_value_as_string(value, NULL), "draft") == 0);

    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(engine, "show | display set",
                                         strlen("show | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "set description \"three\"\n") == 0);
    jushell_result_destroy(result);
    result =
        jushell_engine_execute_line(engine, "configure", strlen("configure"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    output.length = 0;
    output.bytes[0] = '\0';
    result = jushell_engine_execute_line(
        engine, "show description | display set",
        strlen("show description | display set"));
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(strcmp(output.bytes, "set description \"draft\"\n") == 0);
    jushell_result_destroy(result);

    jushell_path_destroy(description);
    jushell_engine_close(engine);
    remove_state_directory(state_directory);
    (void)rmdir(parent);
}

int main(void) {
    test_engine_open_validates_config_and_starts_operational();
    test_line_tokenization_handles_quotes_escapes_and_adjacency();
    test_custom_commands_are_mode_specific_and_core_names_are_reserved();
    test_custom_command_safe_mutations_persist_and_validate();
    test_custom_command_failure_uses_structured_result();
    test_line_parser_rejects_malformed_or_unsupported_syntax();
    test_configure_edit_up_and_top_preserve_working_path_rules();
    test_set_and_delete_persist_candidate_mutations();
    test_show_uses_mode_tree_and_host_output();
    test_engine_uses_configured_renderer_overrides();
    test_run_renders_successful_custom_warnings_through_result_renderer();
    test_batch_stops_at_first_failure_and_keeps_prior_edits();
    test_run_uses_host_lines_and_output_with_mode_prompts();
    test_commit_history_rollback_and_discard_use_commit_context();
    test_shell_commit_and_revision_workflow_reopens();
    return failures == 0 ? 0 : 1;
}
