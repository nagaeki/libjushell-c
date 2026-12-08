#include <jushell/jushell.h>

#include <stdio.h>
#include <string.h>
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

static const jushell_node_desc timeout_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "timeout",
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
};

static const jushell_node_desc root_children[] = {timeout_schema};

static const jushell_node_desc root_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    root_children,
    sizeof(root_children) / sizeof(root_children[0]),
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

static const char *const inet_values[] = {"inet", "inet6"};

static const jushell_node_desc family_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "inet",
        JUSHELL_NODE_LEAF,
        false,
        NULL,
        0,
        NULL,
        NULL,
        NULL,
        JUSHELL_LEAF_ENUM,
        inet_values,
        sizeof(inet_values) / sizeof(inet_values[0]),
        NULL,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc interface_item_children[] = {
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
        "family",
        JUSHELL_NODE_OBJECT,
        false,
        family_children,
        sizeof(family_children) / sizeof(family_children[0]),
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

static const jushell_node_desc interface_item = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "interface",
    JUSHELL_NODE_OBJECT,
    false,
    interface_item_children,
    sizeof(interface_item_children) / sizeof(interface_item_children[0]),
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

static const jushell_node_desc server_item_children[] = {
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
    server_item_children,
    sizeof(server_item_children) / sizeof(server_item_children[0]),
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
    if (key_length == 4 && memcmp(key, "warn", 4) == 0) {
        CHECK(jushell_result_add_warning(result, "map key warning"));
    }
    return JUSHELL_STATUS_OK;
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
    if (proposed != NULL && jushell_value_as_uint64(proposed) >= 9000) {
        (void)jushell_result_add_warning(result, "large MTU");
    }
    return JUSHELL_STATUS_OK;
}

static const jushell_node_desc representative_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "interfaces",
        JUSHELL_NODE_LIST,
        false,
        NULL,
        0,
        NULL,
        &interface_item,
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
        &server_item,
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
};

static const jushell_node_desc representative_schema = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    representative_children,
    sizeof(representative_children) / sizeof(representative_children[0]),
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

static jushell_path *
path(const char *text, jushell_result **result)
{
    return jushell_path_create(text, strlen(text), result);
}

static void
set_uint64(jushell_tree *tree, const char *text, uint64_t number)
{
    jushell_result *result = NULL;
    jushell_path *target = path(text, &result);
    jushell_value *value = jushell_value_uint64(number, NULL);
    CHECK(target != NULL);
    CHECK(value != NULL);
    jushell_result_destroy(result);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    jushell_value_destroy(value);
}

static const jushell_node_desc duplicate_children[] = {
    timeout_schema,
    timeout_schema,
};

static const jushell_node_desc duplicate_children_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    duplicate_children,
    sizeof(duplicate_children) / sizeof(duplicate_children[0]),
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

static const jushell_node_desc missing_dynamic_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "entries",
        JUSHELL_NODE_MAP,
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
    },
};

static const jushell_node_desc missing_dynamic_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    missing_dynamic_children,
    sizeof(missing_dynamic_children) / sizeof(missing_dynamic_children[0]),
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

static const jushell_node_desc optional_identity_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "name",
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

static const jushell_node_desc optional_identity_item = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "item",
    JUSHELL_NODE_OBJECT,
    false,
    optional_identity_children,
    sizeof(optional_identity_children) /
        sizeof(optional_identity_children[0]),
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

static const jushell_node_desc invalid_list_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "items",
        JUSHELL_NODE_LIST,
        false,
        NULL,
        0,
        NULL,
        &optional_identity_item,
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

static const jushell_node_desc invalid_list_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    invalid_list_children,
    sizeof(invalid_list_children) / sizeof(invalid_list_children[0]),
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

static const jushell_node_desc invalid_leaf_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "bad",
        JUSHELL_NODE_LEAF,
        false,
        timeout_schema.children,
        1,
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

static const jushell_node_desc invalid_leaf_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    invalid_leaf_children,
    sizeof(invalid_leaf_children) / sizeof(invalid_leaf_children[0]),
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

static const char *const duplicate_enum_values[] = {"one", "one"};
static const jushell_node_desc duplicate_enum_children[] = {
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
        duplicate_enum_values,
        sizeof(duplicate_enum_values) /
            sizeof(duplicate_enum_values[0]),
        NULL,
        NULL,
        NULL,
        NULL,
    },
};

static const jushell_node_desc duplicate_enum_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    duplicate_enum_children,
    sizeof(duplicate_enum_children) / sizeof(duplicate_enum_children[0]),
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

static const jushell_node_desc null_name_children[] = {
    timeout_schema,
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        NULL,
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

static const jushell_node_desc null_name_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    null_name_children,
    sizeof(null_name_children) / sizeof(null_name_children[0]),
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

static const jushell_node_desc unused_children_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    &timeout_schema,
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

static const jushell_node_desc cyclic_map = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "entry",
    JUSHELL_NODE_MAP,
    false,
    NULL,
    0,
    &cyclic_map,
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

static const jushell_node_desc cyclic_children[] = {cyclic_map};

static const jushell_node_desc cyclic_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    cyclic_children,
    sizeof(cyclic_children) / sizeof(cyclic_children[0]),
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

static const jushell_node_desc unused_leaf_fields_children[] = {
    {
        JUSHELL_ABI_VERSION,
        sizeof(jushell_node_desc),
        "value",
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
        reject_bad_map_key,
        (void *)1,
    },
};

static const jushell_node_desc unused_leaf_fields_root = {
    JUSHELL_ABI_VERSION,
    sizeof(jushell_node_desc),
    "root",
    JUSHELL_NODE_OBJECT,
    false,
    unused_leaf_fields_children,
    sizeof(unused_leaf_fields_children) /
        sizeof(unused_leaf_fields_children[0]),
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
expect_invalid_schema(const jushell_node_desc *schema)
{
    jushell_result *result = jushell_schema_validate(schema);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL);
    jushell_result_destroy(result);
}

static void
expect_cyclic_schema_rejected_without_crashing(void)
{
    pid_t child = fork();
    int child_status = 0;

    CHECK(child >= 0);
    if (child == 0) {
        jushell_result *result = jushell_schema_validate(&cyclic_root);
        int exit_code =
            result != NULL &&
                    jushell_result_status(result) ==
                        JUSHELL_STATUS_INVALID_VALUE &&
                    jushell_result_message(result) != NULL
                ? 0
                : 1;
        jushell_result_destroy(result);
        _exit(exit_code);
    }
    if (child > 0) {
        CHECK(waitpid(child, &child_status, 0) == child);
        CHECK(WIFEXITED(child_status));
        if (WIFEXITED(child_status)) {
            CHECK(WEXITSTATUS(child_status) == 0);
        }
    }
}

static void
test_schema_validation(void)
{
    jushell_result *result = jushell_schema_validate(
        &representative_schema);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    expect_invalid_schema(&duplicate_children_root);
    expect_invalid_schema(&missing_dynamic_root);
    expect_invalid_schema(&invalid_list_root);
    expect_invalid_schema(&invalid_leaf_root);
    expect_invalid_schema(&duplicate_enum_root);
    expect_invalid_schema(&null_name_root);
    expect_invalid_schema(&unused_children_root);
    expect_invalid_schema(&unused_leaf_fields_root);
    expect_cyclic_schema_rejected_without_crashing();
    expect_invalid_schema(NULL);
}

static void
test_scalar_set_and_get(void)
{
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&root_schema, &result);
    jushell_path *path = NULL;
    jushell_value *value = NULL;
    const jushell_value *stored;

    CHECK(tree != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    path = jushell_path_create("/timeout", strlen("/timeout"), &result);
    CHECK(path != NULL);
    CHECK(strcmp(jushell_path_text(path), "/timeout") == 0);
    CHECK(jushell_path_segment_count(path) == 1);
    CHECK(strcmp(jushell_path_segment(path, 0), "timeout") == 0);
    jushell_result_destroy(result);

    value = jushell_value_int64(42, NULL);
    CHECK(value != NULL);
    result = jushell_tree_set(tree, path, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_result_path(result) != NULL);
    CHECK(strcmp(jushell_result_path(result), "/timeout") == 0);
    jushell_result_destroy(result);

    stored = jushell_tree_get(tree, path, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_type(stored) == JUSHELL_LEAF_INT64);
    CHECK(jushell_value_as_int64(stored) == 42);
    jushell_result_destroy(result);

    CHECK(jushell_tree_contains(tree, path));
    CHECK(jushell_tree_kind_at(tree, path, &result) == JUSHELL_NODE_LEAF);
    jushell_result_destroy(result);

    jushell_value_destroy(value);
    jushell_path_destroy(path);
    jushell_tree_destroy(tree);
}

static void
test_representative_schema_tree(void)
{
    jushell_result *result = NULL;
    jushell_tree *tree = jushell_tree_create(&representative_schema, &result);
    jushell_tree *snapshot = NULL;
    jushell_path *target = NULL;
    jushell_value *value = NULL;
    const jushell_value *stored = NULL;

    CHECK(tree != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    set_uint64(tree, "/interfaces/wan/mtu", 1500);
    set_uint64(tree, "/interfaces/lan/mtu", 1400);
    set_uint64(tree, "/servers/api/port", 8080);
    set_uint64(tree, "/mtu", 9000);

    target = path("/interfaces/wan/enabled", &result);
    value = jushell_value_bool(true, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    jushell_value_destroy(value);

    target = path("/interfaces/wan/family/inet", &result);
    value = jushell_value_enum("inet", 4, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    stored = jushell_tree_get(tree, target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_type(stored) == JUSHELL_LEAF_ENUM);
    {
        size_t length = 0;
        CHECK(strcmp(jushell_value_as_string(stored, &length), "inet") == 0);
        CHECK(length == 4);
    }
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    value = jushell_value_enum("ipx", 3, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(target);

    target = path("/description", &result);
    value = jushell_value_string("edge", 4, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(target);

    target = path("/offset", &result);
    value = jushell_value_int64(-7, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    stored = jushell_tree_get(tree, target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_int64(stored) == -7);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(target);

    target = path("/threshold", &result);
    value = jushell_value_double(1.5, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    stored = jushell_tree_get(tree, target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_double(stored) == 1.5);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(target);

    target = path("/interfaces", &result);
    CHECK(target != NULL);
    CHECK(jushell_tree_kind_at(tree, target, &result) == JUSHELL_NODE_LIST);
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    target = path("/interfaces/wan", &result);
    CHECK(jushell_tree_kind_at(tree, target, &result) == JUSHELL_NODE_OBJECT);
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    target = path("/servers/api/port", &result);
    stored = jushell_tree_get(tree, target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_uint64(stored) == 8080);
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    target = path("/servers/warn/port/extra", &result);
    value = jushell_value_uint64(1, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_PATH);
    CHECK(jushell_result_warning_count(result) == 1);
    CHECK(jushell_result_warning(result, 0) != NULL);
    if (jushell_result_warning(result, 0) != NULL) {
        CHECK(
            strcmp(jushell_result_warning(result, 0), "map key warning") == 0);
    }
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    jushell_value_destroy(value);

    target = path("/servers/warn/port", &result);
    value = jushell_value_uint64(8081, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_result_warning_count(result) == 1);
    CHECK(jushell_result_warning(result, 0) != NULL);
    if (jushell_result_warning(result, 0) != NULL) {
        CHECK(
            strcmp(jushell_result_warning(result, 0), "map key warning") == 0);
    }
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    jushell_value_destroy(value);

    target = path("/interfaces/wan/name", &result);
    value = jushell_value_string("wan2", 4, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    value = jushell_value_string("wan", 3, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    result = jushell_tree_delete(tree, target);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_PATH);
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    target = path("/mtu", &result);
    value = jushell_value_string("not-a-number", 12, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(target);

    target = path("/unknown", &result);
    value = jushell_value_uint64(1, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_PATH);
    CHECK(jushell_result_path(result) != NULL);
    CHECK(strcmp(jushell_result_path(result), "/unknown") == 0);
    jushell_result_destroy(result);
    CHECK(!jushell_tree_contains(tree, target));
    jushell_path_destroy(target);
    jushell_value_destroy(value);

    snapshot = jushell_tree_copy(tree, &result);
    CHECK(snapshot != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    target = path("/mtu", &result);
    value = jushell_value_uint64(1500, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_value_destroy(value);

    stored = jushell_tree_get(snapshot, target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_uint64(stored) == 9000);
    jushell_result_destroy(result);
    stored = jushell_tree_get(tree, target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_uint64(stored) == 1500);
    jushell_result_destroy(result);
    jushell_path_destroy(target);

    set_uint64(tree, "/interfaces/wan/mtu", 1600);
    target = path("/interfaces/wan", &result);
    result = jushell_tree_delete(tree, target);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(!jushell_tree_contains(tree, target));
    jushell_path_destroy(target);

    target = path("/interfaces/lan", &result);
    CHECK(jushell_tree_contains(tree, target));
    jushell_path_destroy(target);

    target = path("/servers/bad/port", &result);
    value = jushell_value_uint64(1, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL);
    CHECK(strcmp(jushell_result_message(result), "map key rejected") == 0);
    jushell_result_destroy(result);
    CHECK(!jushell_tree_contains(tree, target));
    jushell_path_destroy(target);
    jushell_value_destroy(value);

    target = path("/mtu", &result);
    value = jushell_value_uint64(0, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_VALIDATION_FAILED);
    CHECK(jushell_result_message(result) != NULL);
    CHECK(strcmp(jushell_result_message(result), "MTU must be positive") == 0);
    jushell_result_destroy(result);
    stored = jushell_tree_get(tree, target, &result);
    CHECK(stored != NULL);
    CHECK(jushell_value_as_uint64(stored) == 1500);
    jushell_result_destroy(result);
    jushell_path_destroy(target);
    jushell_value_destroy(value);

    target = path("/mtu", &result);
    value = jushell_value_uint64(9000, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(jushell_result_warning_count(result) == 1);
    CHECK(jushell_result_warning(result, 0) != NULL);
    CHECK(strcmp(jushell_result_warning(result, 0), "large MTU") == 0);
    CHECK(jushell_result_path(result) != NULL);
    CHECK(strcmp(jushell_result_path(result), "/mtu") == 0);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    value = jushell_value_uint64(1500, NULL);
    result = jushell_tree_set(tree, target, value);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    jushell_value_destroy(value);
    jushell_path_destroy(target);

    jushell_tree_destroy(snapshot);
    jushell_tree_destroy(tree);
}

int
main(void)
{
    test_schema_validation();
    test_scalar_set_and_get();
    test_representative_schema_tree();
    if (failures != 0) {
        fprintf(stderr, "%d test check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
