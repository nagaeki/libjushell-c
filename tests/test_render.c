#include <jushell/jushell.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    JUSHELL_LEAF_STRING,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
    NULL,
};

static const jushell_node_desc nested_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "beta",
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
        "ratio",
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
};

static const jushell_node_desc nested_root_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "alpha",
        JUSHELL_NODE_OBJECT,
        false,
        nested_children,
        sizeof(nested_children) / sizeof(nested_children[0]),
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
    },
};

static const jushell_node_desc nested_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    nested_root_children,
    sizeof(nested_root_children) / sizeof(nested_root_children[0]),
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

static const jushell_node_desc server_children[] = {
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

static const jushell_node_desc server_item = {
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

static const jushell_node_desc map_root_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "servers",
        JUSHELL_NODE_MAP,
        false,
        NULL,
        0,
        &server_item,
        NULL,
        NULL,
        0,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc map_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    map_root_children,
    sizeof(map_root_children) / sizeof(map_root_children[0]),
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

static const jushell_node_desc interface_item_schema = {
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

static const jushell_node_desc list_root_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "interfaces",
        JUSHELL_NODE_LIST,
        false,
        NULL,
        0,
        NULL,
        &interface_item_schema,
        "name",
        0,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc list_root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    list_root_children,
    sizeof(list_root_children) / sizeof(list_root_children[0]),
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
test_empty_root_hierarchy_is_an_empty_string(void)
{
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&empty_root_schema, &result);
    jushell_path *root_path;
    char *rendered;

    CHECK(tree != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = NULL;
    rendered = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, "") == 0);
    }
    jushell_render_string_destroy(rendered);

    root_path = jushell_path_create("/", 1, &result);
    CHECK(root_path != NULL);
    jushell_result_destroy(result);
    result = NULL;
    rendered = jushell_render_tree(
        tree, root_path, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, "") == 0);
    }

    jushell_render_string_destroy(rendered);
    jushell_path_destroy(root_path);
    jushell_tree_destroy(tree);
}

static void
test_nested_hierarchy_uses_schema_order(void)
{
    static const char *expected =
        "alpha {\n"
        "    beta \"value\";\n"
        "}\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&nested_root_schema, &result);
    jushell_path *path = NULL;
    jushell_value *value = NULL;
    char *rendered = NULL;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    path = jushell_path_create(
        "/alpha/beta", strlen("/alpha/beta"), &result);
    CHECK(path != NULL);
    value = jushell_value_string("value", strlen("value"), &result);
    CHECK(value != NULL);
    result = jushell_tree_set(tree, path, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = NULL;

    rendered = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, expected) == 0);
    }

    jushell_render_string_destroy(rendered);
    jushell_value_destroy(value);
    jushell_path_destroy(path);
    jushell_tree_destroy(tree);
}

static bool
set_uint64(jushell_tree *tree, const char *path_text, uint64_t number)
{
    jushell_result *result = NULL;
    jushell_path *path = jushell_path_create(
        path_text, strlen(path_text), &result);
    jushell_value *value = jushell_value_uint64(number, &result);
    bool set = false;

    CHECK(path != NULL);
    CHECK(value != NULL);
    if (path != NULL && value != NULL) {
        result = jushell_tree_set(tree, path, value);
        CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
        set = jushell_result_status(result) == JUSHELL_STATUS_OK;
    }
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(path);
    return set;
}

static bool
set_string_length(
    jushell_tree *tree,
    const char *path_text,
    const char *text,
    size_t length)
{
    jushell_result *result = NULL;
    jushell_path *path = jushell_path_create(
        path_text, strlen(path_text), &result);
    jushell_value *value = jushell_value_string(text, length, &result);
    bool set = false;

    CHECK(path != NULL);
    CHECK(value != NULL);
    if (path != NULL && value != NULL) {
        result = jushell_tree_set(tree, path, value);
        CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
        set = jushell_result_status(result) == JUSHELL_STATUS_OK;
    }
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(path);
    return set;
}

static bool
set_string(jushell_tree *tree, const char *path_text, const char *text)
{
    return set_string_length(tree, path_text, text, strlen(text));
}

static bool
set_double(jushell_tree *tree, const char *path_text, double number)
{
    jushell_result *result = NULL;
    jushell_path *path = jushell_path_create(
        path_text, strlen(path_text), &result);
    jushell_value *value = jushell_value_double(number, &result);
    bool set = false;

    CHECK(path != NULL);
    CHECK(value != NULL);
    if (path != NULL && value != NULL) {
        result = jushell_tree_set(tree, path, value);
        CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
        set = jushell_result_status(result) == JUSHELL_STATUS_OK;
    }
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(path);
    return set;
}

static void
test_map_keys_render_in_bytewise_order(void)
{
    static const char *expected =
        "servers {\n"
        "    api {\n"
        "        port 8443;\n"
        "    }\n"
        "    web {\n"
        "        port 80;\n"
        "    }\n"
        "}\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&map_root_schema, &result);
    char *rendered;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(set_uint64(tree, "/servers/web/port", 80));
    CHECK(set_uint64(tree, "/servers/api/port", 8443));

    rendered = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, expected) == 0);
    }

    jushell_render_string_destroy(rendered);
    jushell_tree_destroy(tree);
}

static void
test_named_list_items_use_identity_names_in_stored_order(void)
{
    static const char *expected =
        "interfaces {\n"
        "    wan {\n"
        "        mtu 9000;\n"
        "    }\n"
        "    lan {\n"
        "        mtu 1500;\n"
        "    }\n"
        "}\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&list_root_schema, &result);
    char *rendered;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(set_string(tree, "/interfaces/wan/name", "wan"));
    CHECK(set_uint64(tree, "/interfaces/wan/mtu", 9000));
    CHECK(set_string(tree, "/interfaces/lan/name", "lan"));
    CHECK(set_uint64(tree, "/interfaces/lan/mtu", 1500));

    rendered = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, expected) == 0);
    }

    jushell_render_string_destroy(rendered);
    jushell_tree_destroy(tree);
}

static void
test_set_lines_are_absolute_and_deterministic(void)
{
    static const char *expected =
        "set servers api port 8443\n"
        "set servers web port 80\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&map_root_schema, &result);
    char *rendered;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(set_uint64(tree, "/servers/web/port", 80));
    CHECK(set_uint64(tree, "/servers/api/port", 8443));

    rendered = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_SET, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, expected) == 0);
    }

    jushell_render_string_destroy(rendered);
    jushell_tree_destroy(tree);
}

static void
test_subtree_rendering_preserves_absolute_set_identity(void)
{
    static const char *expected_hierarchy =
        "interfaces {\n"
        "    \"wan edge\" {\n"
        "        mtu 9000;\n"
        "    }\n"
        "}\n";
    static const char *expected_set =
        "set interfaces \"wan edge\" mtu 9000\n";
    static const char *expected_item_hierarchy =
        "\"wan edge\" {\n"
        "    mtu 9000;\n"
        "}\n";
    static const char *expected_item_set =
        "set interfaces \"wan edge\" mtu 9000\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&list_root_schema, &result);
    jushell_path *subtree;
    jushell_path *item_subtree;
    char *hierarchy;
    char *set_lines;
    char *item_hierarchy;
    char *item_set_lines;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(set_string(
        tree, "/interfaces/wan edge/name", "wan edge"));
    CHECK(set_uint64(tree, "/interfaces/wan edge/mtu", 9000));
    subtree = jushell_path_create(
        "/interfaces", strlen("/interfaces"), &result);
    CHECK(subtree != NULL);

    hierarchy = jushell_render_tree(
        tree, subtree, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(hierarchy != NULL);
    CHECK(result == NULL);
    if (hierarchy != NULL) {
        CHECK(strcmp(hierarchy, expected_hierarchy) == 0);
    }
    result = NULL;
    set_lines = jushell_render_tree(
        tree, subtree, JUSHELL_RENDER_SET, NULL, &result);
    CHECK(set_lines != NULL);
    CHECK(result == NULL);
    if (set_lines != NULL) {
        CHECK(strcmp(set_lines, expected_set) == 0);
    }
    jushell_render_string_destroy(set_lines);
    jushell_render_string_destroy(hierarchy);

    result = NULL;
    item_subtree = jushell_path_create(
        "/interfaces/wan edge",
        strlen("/interfaces/wan edge"),
        &result);
    CHECK(item_subtree != NULL);
    result = NULL;
    item_hierarchy = jushell_render_tree(
        tree, item_subtree, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(item_hierarchy != NULL);
    CHECK(result == NULL);
    if (item_hierarchy != NULL) {
        CHECK(strcmp(item_hierarchy, expected_item_hierarchy) == 0);
    }
    result = NULL;
    item_set_lines = jushell_render_tree(
        tree, item_subtree, JUSHELL_RENDER_SET, NULL, &result);
    CHECK(item_set_lines != NULL);
    CHECK(result == NULL);
    if (item_set_lines != NULL) {
        CHECK(strcmp(item_set_lines, expected_item_set) == 0);
    }

    jushell_render_string_destroy(item_set_lines);
    jushell_render_string_destroy(item_hierarchy);
    jushell_path_destroy(item_subtree);
    jushell_path_destroy(subtree);
    jushell_tree_destroy(tree);
}

static void
test_unicode_and_escaped_strings_render_canonically(void)
{
    static const char escaped_value[] =
        "quote \" slash \\ line\n tab\t control \001 日本語";
    static const char set_value[] =
        "quote \" slash \\ tab\t 日本語";
    static const char *expected_hierarchy =
        "alpha {\n"
        "    beta \"quote \\\" slash \\\\ line\\n tab\\t "
        "control \\u0001 日本語\";\n"
        "}\n";
    static const char *expected_set =
        "set alpha beta \"quote \\\" slash \\\\ tab\t 日本語\"\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&nested_root_schema, &result);
    char *hierarchy;
    char *set_lines;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(set_string(tree, "/alpha/beta", escaped_value));

    hierarchy = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(hierarchy != NULL);
    CHECK(result == NULL);
    if (hierarchy != NULL) {
        CHECK(strcmp(hierarchy, expected_hierarchy) == 0);
    }
    result = NULL;
    set_lines = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_SET, NULL, &result);
    CHECK(set_lines == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(strstr(jushell_result_message(result), "input grammar") != NULL);
    jushell_result_destroy(result);
    result = NULL;

    CHECK(set_string(tree, "/alpha/beta", set_value));
    set_lines = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_SET, NULL, &result);
    CHECK(set_lines != NULL);
    CHECK(result == NULL);
    if (set_lines != NULL) {
        CHECK(strcmp(set_lines, expected_set) == 0);
    }

    jushell_render_string_destroy(set_lines);
    jushell_render_string_destroy(hierarchy);
    jushell_tree_destroy(tree);
}

static void
test_set_lines_reject_embedded_nul(void)
{
    static const char value[] = {'a', '\0', 'b'};
    static const char *expected_hierarchy =
        "alpha {\n"
        "    beta \"a\\u0000b\";\n"
        "}\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&nested_root_schema, &result);
    char *hierarchy;
    char *set_lines;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(set_string_length(tree, "/alpha/beta", value, sizeof(value)));

    hierarchy = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(hierarchy != NULL);
    CHECK(result == NULL);
    if (hierarchy != NULL) {
        CHECK(strcmp(hierarchy, expected_hierarchy) == 0);
    }
    result = NULL;
    set_lines = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_SET, NULL, &result);
    CHECK(set_lines == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(strstr(jushell_result_message(result), "input grammar") != NULL);

    jushell_result_destroy(result);
    jushell_render_string_destroy(hierarchy);
    jushell_tree_destroy(tree);
}

static void
test_double_rendering_uses_canonical_decimal_point(void)
{
    static const char *expected =
        "alpha {\n"
        "    ratio 1.5;\n"
        "}\n";
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&nested_root_schema, &result);
    char *rendered;

    CHECK(tree != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(set_double(tree, "/alpha/ratio", 1.5));

    rendered = jushell_render_tree(
        tree, NULL, JUSHELL_RENDER_HIERARCHY, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, expected) == 0);
    }

    jushell_render_string_destroy(rendered);
    jushell_tree_destroy(tree);
}

static bool
commit_description(
    jushell_commit_context *context,
    const char *description)
{
    jushell_result *result = NULL;
    jushell_path *path = jushell_path_create(
        "/alpha/beta", strlen("/alpha/beta"), &result);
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
    }
    jushell_result_destroy(result);
    jushell_path_destroy(path);
    return committed;
}

static void
test_history_marks_current_and_renders_metadata(void)
{
    static const char metadata[] =
        "{\"zones\":[\"core\"],\"host\":\"edge\","
        "\"site\":{\"region\":\"tokyo\"}}";
    char parent_template[] = "/tmp/jushell-render-test-XXXXXX";
    char state_directory[1024];
    char *parent = mkdtemp(parent_template);
    jushell_commit_config config;
    jushell_commit_context *context;
    jushell_state_store *store;
    jushell_revision_history *history;
    jushell_result *result = NULL;
    jushell_tree *current;
    uint64_t current_id = 0;
    char *rendered;
    const char *second_line;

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
    config.schema = &nested_root_schema;
    config.host_metadata = metadata;
    config.host_metadata_length = strlen(metadata);

    context = jushell_commit_context_open(&config, &result);
    CHECK(context != NULL);
    jushell_result_destroy(result);
    result = NULL;
    CHECK(commit_description(context, "first"));
    CHECK(commit_description(context, "second"));
    jushell_commit_context_close(context);

    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    jushell_result_destroy(result);
    result = NULL;
    current = jushell_revision_load_current(
        store, &nested_root_schema, &current_id, &result);
    CHECK(current != NULL);
    jushell_result_destroy(result);
    result = NULL;
    history = jushell_revision_history_load(store, current_id, &result);
    CHECK(history != NULL);
    jushell_result_destroy(result);
    result = NULL;

    rendered = jushell_render_history(history, NULL, &result);
    CHECK(rendered != NULL);
    CHECK(result == NULL);
    if (rendered != NULL) {
        CHECK(strncmp(
                  rendered,
                  "* id=2 committed-at=",
                  strlen("* id=2 committed-at=")) == 0);
        CHECK(strstr(
                  rendered,
                  " parent=1 metadata={\"host\":\"edge\","
                  "\"site\":\"{...}\",\"zones\":\"[...]\"}\n") != NULL);
        second_line = strchr(rendered, '\n');
        CHECK(second_line != NULL);
        if (second_line != NULL) {
            CHECK(strncmp(
                      second_line + 1,
                      "  id=1 committed-at=",
                      strlen("  id=1 committed-at=")) == 0);
            CHECK(strstr(
                      second_line + 1,
                      " parent=0 metadata={\"host\":\"edge\","
                      "\"site\":\"{...}\",\"zones\":\"[...]\"}\n") != NULL);
        }
    }

    jushell_render_string_destroy(rendered);
    jushell_revision_history_destroy(history);
    jushell_tree_destroy(current);
    jushell_state_store_close(store);
    remove_state_directory(parent, state_directory);
}

static void
test_structured_result_renders_warnings_without_global_streams(void)
{
    static const char *expected =
        "status: invalid-value\n"
        "message: \"bad \\\"value\\\"\\nnext\"\n"
        "path: \"/interfaces/wan edge\"\n"
        "warning: \"first\"\n"
        "warning: \"second \\\"warning\\\"\"\n";
    jushell_result *diagnostic = NULL;
    jushell_result *structured = jushell_result_create(
        JUSHELL_STATUS_INVALID_VALUE,
        "bad \"value\"\nnext");
    char *rendered;

    CHECK(structured != NULL);
    CHECK(jushell_result_set_path(structured, "/interfaces/wan edge"));
    CHECK(jushell_result_add_warning(structured, "first"));
    CHECK(jushell_result_add_warning(structured, "second \"warning\""));

    rendered = jushell_render_result(structured, NULL, &diagnostic);
    CHECK(rendered != NULL);
    CHECK(diagnostic == NULL);
    if (rendered != NULL) {
        CHECK(strcmp(rendered, expected) == 0);
    }

    jushell_render_string_destroy(rendered);
    jushell_result_destroy(structured);
}

int
main(void)
{
    test_empty_root_hierarchy_is_an_empty_string();
    test_nested_hierarchy_uses_schema_order();
    test_map_keys_render_in_bytewise_order();
    test_named_list_items_use_identity_names_in_stored_order();
    test_set_lines_are_absolute_and_deterministic();
    test_subtree_rendering_preserves_absolute_set_identity();
    test_unicode_and_escaped_strings_render_canonically();
    test_set_lines_reject_embedded_nul();
    test_double_rendering_uses_canonical_decimal_point();
    test_history_marks_current_and_renders_metadata();
    test_structured_result_renders_warnings_without_global_streams();
    if (failures != 0) {
        fprintf(stderr, "%d render check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
