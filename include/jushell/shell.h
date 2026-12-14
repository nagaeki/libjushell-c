#ifndef JUSHELL_SHELL_H
#define JUSHELL_SHELL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <jushell/commit.h>
#include <jushell/render.h>

typedef struct jushell_engine jushell_engine;

typedef enum jushell_mode {
    JUSHELL_MODE_OPERATIONAL = 1,
    JUSHELL_MODE_CONFIGURATION = 2
} jushell_mode;

typedef enum jushell_io_status {
    JUSHELL_IO_LINE = 1,
    JUSHELL_IO_EOF = 2,
    JUSHELL_IO_ERROR = 3
} jushell_io_status;

typedef jushell_io_status (*jushell_read_line_fn)(void *context,
                                                  const char **bytes,
                                                  size_t *length);

typedef bool (*jushell_write_fn)(void *context, const char *bytes,
                                 size_t length);

typedef char *(*jushell_tree_renderer_fn)(
    void *context, const jushell_tree *tree, const jushell_path *root,
    jushell_render_style style, size_t *length, jushell_result **result);

typedef char *(*jushell_history_renderer_fn)(
    void *context, const jushell_revision_history *history, size_t *length,
    jushell_result **result);

typedef char *(*jushell_result_renderer_fn)(
    void *context, const jushell_result *structured_result, size_t *length,
    jushell_result **result);

/*
 * Custom command paths contain literal tokens and are matched before the
 * remaining tokens are supplied to the callback. Descriptors and their path
 * arrays remain owned by the consumer for the lifetime of the engine.
 */
typedef struct jushell_custom_command_desc jushell_custom_command_desc;

typedef jushell_status (*jushell_custom_command_fn)(void *context,
                                                    jushell_engine *engine,
                                                    int argc,
                                                    const char *const *argv,
                                                    jushell_result *result);

struct jushell_custom_command_desc {
    uint32_t abi_version;
    size_t struct_size;
    const char *const *path;
    size_t path_count;
    const char *help;
    jushell_custom_command_fn run;
    void *context;
};

typedef struct jushell_engine_config jushell_engine_config;

/*
 * The referenced Commit Configuration and all descriptor data supplied here
 * must remain valid and unchanged until jushell_engine_close(). A null prompt
 * selects the default prompt. Renderer results become caller-owned strings
 * released through jushell_render_string_destroy().
 */
struct jushell_engine_config {
    uint32_t abi_version;
    size_t struct_size;
    const jushell_commit_config *commit;
    jushell_read_line_fn read_line;
    void *read_context;
    jushell_write_fn write;
    void *write_context;
    const jushell_custom_command_desc *operational_commands;
    size_t operational_command_count;
    const jushell_custom_command_desc *configuration_commands;
    size_t configuration_command_count;
    const char *operational_prompt;
    const char *configuration_prompt;
    jushell_tree_renderer_fn tree_renderer;
    void *tree_renderer_context;
    jushell_history_renderer_fn history_renderer;
    void *history_renderer_context;
    jushell_result_renderer_fn result_renderer;
    void *result_renderer_context;
};

JUSHELL_PUBLIC jushell_engine *
jushell_engine_open(const jushell_engine_config *config,
                    jushell_result **result);

JUSHELL_PUBLIC jushell_mode jushell_engine_mode(const jushell_engine *engine);

JUSHELL_PUBLIC const jushell_path *
jushell_engine_working_path(const jushell_engine *engine);

JUSHELL_PUBLIC jushell_commit_context *
jushell_engine_commit_context(jushell_engine *engine);

JUSHELL_PUBLIC bool jushell_engine_is_finished(const jushell_engine *engine);

/*
 * The byte range is one logical command and must not contain a newline or NUL.
 * Renderer output is written through the configured host output callback.
 */
JUSHELL_PUBLIC jushell_result *
jushell_engine_execute_line(jushell_engine *engine, const char *line,
                            size_t line_length);

/*
 * Batch lines are NUL-terminated logical commands. Execution stops at the
 * first non-success result, retaining Candidate edits accepted before it.
 */
JUSHELL_PUBLIC jushell_result *
jushell_engine_execute_batch(jushell_engine *engine, const char *const *lines,
                             size_t line_count);

/*
 * run() obtains logical lines from the configured host callback and writes
 * prompts, command output, formatted failures, and warnings attached to
 * successful results through the host output callback. It never uses
 * process-global standard streams.
 */
JUSHELL_PUBLIC jushell_result *jushell_engine_run(jushell_engine *engine);

JUSHELL_PUBLIC jushell_result *jushell_engine_recover(jushell_engine *engine);

JUSHELL_PUBLIC void jushell_engine_close(jushell_engine *engine);

#if defined(JUSHELL_SHELL_IMPLEMENTATION) || defined(JUSHELL_IMPLEMENTATION)
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct jushell_engine {
    jushell_commit_context *commit;
    jushell_mode mode;
    jushell_path *working_path;
    const jushell_engine_config *config;
    bool finished;
};

static bool
jushell_engine_command_list_valid(const jushell_custom_command_desc *commands,
                                  size_t count) {
    if (commands == NULL) {
        return count == 0;
    }
    for (size_t i = 0; i < count; ++i) {
        const jushell_custom_command_desc *command = &commands[i];

        if (command->abi_version != JUSHELL_ABI_VERSION ||
            command->struct_size < sizeof(*command) || command->path == NULL ||
            command->path_count == 0 || command->run == NULL) {
            return false;
        }
        for (size_t j = 0; j < command->path_count; ++j) {
            if (command->path[j] == NULL || command->path[j][0] == '\0') {
                return false;
            }
        }
    }
    return true;
}

static bool jushell_engine_config_valid(const jushell_engine_config *config) {
    return config != NULL && config->abi_version == JUSHELL_ABI_VERSION &&
           config->struct_size >= sizeof(*config) && config->commit != NULL &&
           config->read_line != NULL && config->write != NULL &&
           jushell_engine_command_list_valid(
               config->operational_commands,
               config->operational_command_count) &&
           jushell_engine_command_list_valid(
               config->configuration_commands,
               config->configuration_command_count);
}

typedef struct jushell_engine_tokens {
    char **items;
    size_t count;
    size_t capacity;
} jushell_engine_tokens;

static void jushell_engine_tokens_destroy(jushell_engine_tokens *tokens) {
    for (size_t i = 0; i < tokens->count; ++i) {
        free(tokens->items[i]);
    }
    free(tokens->items);
    memset(tokens, 0, sizeof(*tokens));
}

static bool jushell_engine_tokens_append(jushell_engine_tokens *tokens,
                                         const char *text, size_t length) {
    char *copy;
    char **items;

    if (tokens->count == tokens->capacity) {
        size_t capacity = tokens->capacity == 0 ? 8 : tokens->capacity * 2;
        items = realloc(tokens->items, capacity * sizeof(*items));
        if (items == NULL) {
            return false;
        }
        tokens->items = items;
        tokens->capacity = capacity;
    }
    copy = malloc(length + 1);
    if (copy == NULL) {
        return false;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    tokens->items[tokens->count++] = copy;
    return true;
}

static jushell_result *jushell_engine_tokenize(const char *line,
                                               size_t line_length,
                                               jushell_engine_tokens *tokens) {
    char *token;
    size_t token_length = 0;
    bool token_started = false;
    size_t index = 0;

    if (line == NULL) {
        return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                     "input line is required");
    }
    if (line_length == SIZE_MAX) {
        return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                     "input line is too long");
    }
    if (memchr(line, '\0', line_length) != NULL ||
        memchr(line, '\n', line_length) != NULL) {
        return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                     "input line contains an unsupported byte");
    }
    token = malloc(line_length + 1);
    if (token == NULL) {
        return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                     "out of memory");
    }

    while (index < line_length) {
        unsigned char byte = (unsigned char)line[index];

        if (byte == ' ' || byte == '\t') {
            if (token_started) {
                if (!jushell_engine_tokens_append(tokens, token,
                                                  token_length)) {
                    free(token);
                    return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                                 "out of memory");
                }
                token_length = 0;
                token_started = false;
            }
            ++index;
            continue;
        }
        if (byte == '|') {
            if (token_started) {
                if (!jushell_engine_tokens_append(tokens, token,
                                                  token_length)) {
                    free(token);
                    return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                                 "out of memory");
                }
                token_length = 0;
                token_started = false;
            }
            if (!jushell_engine_tokens_append(tokens, "|", 1)) {
                free(token);
                return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                             "out of memory");
            }
            ++index;
            continue;
        }
        if (byte == '\\') {
            if (index + 1 >= line_length) {
                free(token);
                jushell_engine_tokens_destroy(tokens);
                return jushell_result_create(
                    JUSHELL_STATUS_INVALID_COMMAND,
                    "trailing backslash in input line");
            }
            token[token_length++] = line[index + 1];
            token_started = true;
            index += 2;
            continue;
        }
        if (byte == '\'') {
            token_started = true;
            ++index;
            while (index < line_length && line[index] != '\'') {
                token[token_length++] = line[index++];
            }
            if (index == line_length) {
                free(token);
                jushell_engine_tokens_destroy(tokens);
                return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                             "unterminated single quote");
            }
            ++index;
            continue;
        }
        if (byte == '"') {
            token_started = true;
            ++index;
            while (index < line_length && line[index] != '"') {
                if (line[index] == '\\' && index + 1 < line_length &&
                    (line[index + 1] == '"' || line[index + 1] == '\\')) {
                    token[token_length++] = line[index + 1];
                    index += 2;
                } else {
                    token[token_length++] = line[index++];
                }
            }
            if (index == line_length) {
                free(token);
                jushell_engine_tokens_destroy(tokens);
                return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                             "unterminated double quote");
            }
            ++index;
            continue;
        }
        token[token_length++] = line[index++];
        token_started = true;
    }
    if (token_started &&
        !jushell_engine_tokens_append(tokens, token, token_length)) {
        free(token);
        return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                     "out of memory");
    }
    free(token);
    return jushell_result_create(JUSHELL_STATUS_OK, "line tokenized");
}

static const jushell_custom_command_desc *
jushell_engine_match_custom(const jushell_engine *engine,
                            const jushell_engine_tokens *tokens) {
    const jushell_custom_command_desc *commands;
    size_t count;

    if (engine->mode == JUSHELL_MODE_OPERATIONAL) {
        commands = engine->config->operational_commands;
        count = engine->config->operational_command_count;
    } else {
        commands = engine->config->configuration_commands;
        count = engine->config->configuration_command_count;
    }
    for (size_t i = 0; i < count; ++i) {
        const jushell_custom_command_desc *command = &commands[i];
        bool matches = command->path_count <= tokens->count;

        for (size_t j = 0; matches && j < command->path_count; ++j) {
            matches = strcmp(command->path[j], tokens->items[j]) == 0;
        }
        if (matches) {
            return command;
        }
    }
    return NULL;
}

static bool
jushell_engine_tokens_contain_pipe(const jushell_engine_tokens *tokens) {
    for (size_t i = 0; i < tokens->count; ++i) {
        if (strcmp(tokens->items[i], "|") == 0) {
            return true;
        }
    }
    return false;
}

static jushell_result *jushell_engine_root_path(jushell_path **path) {
    jushell_result *result = NULL;

    *path = jushell_path_from_segments(NULL, 0, &result);
    return result;
}

static jushell_path *
jushell_engine_resolve_tokens(const jushell_engine *engine,
                              const jushell_engine_tokens *tokens, size_t first,
                              size_t last, jushell_result **result) {
    const char *working = jushell_path_text(engine->working_path);
    size_t working_length = strlen(working);
    size_t capacity = working_length + 1;
    char *text;
    size_t length = 0;
    bool absolute;
    jushell_path *path;

    if (first == last) {
        return jushell_path_from_segments(NULL, 0, result);
    }
    absolute = tokens->items[first][0] == '/';
    for (size_t i = first; i < last; ++i) {
        if (tokens->items[i][0] == '\0') {
            if (result != NULL) {
                *result =
                    jushell_result_create(JUSHELL_STATUS_INVALID_PATH,
                                          "path contains an empty segment");
            }
            return NULL;
        }
        if (SIZE_MAX - capacity < strlen(tokens->items[i]) + 2) {
            if (result != NULL) {
                *result = jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                                "path is too long");
            }
            return NULL;
        }
        capacity += strlen(tokens->items[i]) + 2;
    }
    text = malloc(capacity);
    if (text == NULL) {
        if (result != NULL) {
            *result = jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                            "out of memory");
        }
        return NULL;
    }
    text[0] = '\0';
    if (!absolute && strcmp(working, "/") != 0) {
        length = working_length;
        memcpy(text, working, length);
        text[length] = '\0';
    }
    for (size_t i = first; i < last; ++i) {
        const char *item = tokens->items[i];
        size_t item_length = strlen(item);

        if (i == first && absolute) {
            ++item;
            --item_length;
            if (item_length == 0) {
                continue;
            }
        }
        text[length++] = '/';
        memcpy(text + length, item, item_length);
        length += item_length;
        text[length] = '\0';
    }
    if (length == 0) {
        text[length++] = '/';
        text[length] = '\0';
    }
    path = jushell_path_create(text, length, result);
    free(text);
    return path;
}

static jushell_result *jushell_engine_set_working_path(jushell_engine *engine,
                                                       jushell_path *path) {
    jushell_path_destroy(engine->working_path);
    engine->working_path = path;
    return jushell_result_create(JUSHELL_STATUS_OK, "working path changed");
}

static jushell_result *
jushell_engine_enter_configuration(jushell_engine *engine,
                                   const jushell_engine_tokens *tokens,
                                   bool configure) {
    jushell_path *target = NULL;
    jushell_result *path_result = NULL;
    jushell_result *operation_result;

    if (configure && engine->mode != JUSHELL_MODE_OPERATIONAL) {
        return jushell_result_create(
            JUSHELL_STATUS_INVALID_COMMAND,
            "configure is available only in operational mode");
    }
    if (tokens->count == 1) {
        path_result = jushell_engine_root_path(&target);
    } else {
        target = jushell_engine_resolve_tokens(engine, tokens, 1, tokens->count,
                                               &path_result);
    }
    if (target == NULL) {
        return path_result;
    }
    jushell_result_destroy(path_result);
    if (jushell_path_segment_count(target) == 0) {
        operation_result = jushell_result_create(JUSHELL_STATUS_OK,
                                                 "configuration mode entered");
    } else {
        operation_result = jushell_commit_context_edit(engine->commit, target);
    }
    if (jushell_result_status(operation_result) != JUSHELL_STATUS_OK) {
        jushell_path_destroy(target);
        return operation_result;
    }
    jushell_result_destroy(operation_result);
    engine->mode = JUSHELL_MODE_CONFIGURATION;
    return jushell_engine_set_working_path(engine, target);
}

static jushell_result *jushell_engine_ascend(jushell_engine *engine) {
    size_t count = jushell_path_segment_count(engine->working_path);
    const char **segments;
    jushell_path *parent = NULL;
    jushell_result *path_result = NULL;

    if (count == 0) {
        jushell_result *result =
            jushell_result_create(JUSHELL_STATUS_INVALID_PATH,
                                  "cannot ascend above the configuration root");
        (void)jushell_result_set_path(result, "/");
        return result;
    }
    segments = calloc(count, sizeof(*segments));
    if (segments == NULL) {
        return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                     "out of memory");
    }
    for (size_t i = 0; i + 1 < count; ++i) {
        segments[i] = jushell_path_segment(engine->working_path, i);
    }
    parent = jushell_path_from_segments(segments, count - 1, &path_result);
    free(segments);
    if (parent == NULL) {
        return path_result;
    }
    jushell_result_destroy(path_result);
    return jushell_engine_set_working_path(engine, parent);
}

static jushell_result *jushell_engine_top(jushell_engine *engine) {
    jushell_path *root = NULL;
    jushell_result *result = jushell_engine_root_path(&root);

    if (root == NULL) {
        return result;
    }
    jushell_result_destroy(result);
    return jushell_engine_set_working_path(engine, root);
}

static bool
jushell_engine_is_core_command(const jushell_engine_tokens *tokens) {
    static const char *const names[] = {
        "configure", "edit",   "up",       "top",     "show",   "exit",
        "set",       "delete", "rollback", "discard", "commit",
    };

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (strcmp(tokens->items[0], names[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool
jushell_engine_show_pipe_valid(const jushell_engine_tokens *tokens) {
    size_t pipe_index = SIZE_MAX;

    if (tokens->count < 4 || strcmp(tokens->items[0], "show") != 0) {
        return false;
    }
    for (size_t i = 1; i < tokens->count; ++i) {
        if (strcmp(tokens->items[i], "|") != 0) {
            continue;
        }
        if (pipe_index != SIZE_MAX) {
            return false;
        }
        pipe_index = i;
    }
    return pipe_index != SIZE_MAX && tokens->count == pipe_index + 3 &&
           strcmp(tokens->items[pipe_index + 1], "display") == 0 &&
           strcmp(tokens->items[pipe_index + 2], "set") == 0 &&
           !(pipe_index == 2 && strcmp(tokens->items[1], "history") == 0);
}

static bool jushell_engine_parse_size(const char *text, size_t *value) {
    char *end = NULL;
    unsigned long long parsed;

    if (text == NULL || text[0] == '\0' || text[0] == '-' || text[0] == '+') {
        return false;
    }
    errno = 0;
    parsed = strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0' ||
        parsed > (unsigned long long)SIZE_MAX) {
        return false;
    }
    *value = (size_t)parsed;
    return true;
}

static bool jushell_engine_parse_revision(const char *text, uint64_t *value) {
    char *end = NULL;
    unsigned long long parsed;

    if (text == NULL || text[0] == '\0' || text[0] == '-' || text[0] == '+') {
        return false;
    }
    errno = 0;
    parsed = strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0' || parsed == 0 ||
        parsed > UINT64_MAX) {
        return false;
    }
    *value = (uint64_t)parsed;
    return true;
}

static jushell_result *jushell_engine_write_output(jushell_engine *engine,
                                                   const char *bytes,
                                                   size_t length) {
    if (length == 0) {
        return jushell_result_create(JUSHELL_STATUS_OK, "output rendered");
    }
    if (!engine->config->write(engine->config->write_context, bytes, length)) {
        return jushell_result_create(JUSHELL_STATUS_IO_ERROR,
                                     "host output callback failed");
    }
    return jushell_result_create(JUSHELL_STATUS_OK, "output rendered");
}

static jushell_result *
jushell_engine_show(jushell_engine *engine,
                    const jushell_engine_tokens *tokens) {
    const jushell_tree *tree;
    jushell_path *path = NULL;
    const jushell_path *render_root = NULL;
    jushell_render_style style = JUSHELL_RENDER_HIERARCHY;
    size_t path_first = 1;
    size_t path_last = tokens->count;
    jushell_result *result = NULL;
    char *rendered;
    size_t length = 0;

    const jushell_revision_history *history;

    if (tokens->count >= 2 && strcmp(tokens->items[1], "history") == 0) {
        history = jushell_commit_context_history(engine->commit);
        if (tokens->count != 2 || history == NULL) {
            return jushell_result_create(
                tokens->count == 2 ? JUSHELL_STATUS_INTERNAL_ERROR
                                   : JUSHELL_STATUS_INVALID_COMMAND,
                tokens->count == 2 ? "revision history is unavailable"
                                   : "history does not accept a path");
        }
        rendered = engine->config->history_renderer != NULL
                       ? engine->config->history_renderer(
                             engine->config->history_renderer_context, history,
                             &length, &result)
                       : jushell_render_history(history, &length, &result);
        if (rendered == NULL) {
            return result != NULL
                       ? result
                       : jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                               "history rendering failed");
        }
        jushell_result_destroy(result);
        result = NULL;
        result = jushell_engine_write_output(engine, rendered, length);
        jushell_render_string_destroy(rendered);
        return result;
    }
    if (jushell_engine_tokens_contain_pipe(tokens)) {
        style = JUSHELL_RENDER_SET;
        for (size_t i = 1; i < tokens->count; ++i) {
            if (strcmp(tokens->items[i], "|") == 0) {
                path_last = i;
                break;
            }
        }
    }
    if (path_first == path_last) {
        if (engine->mode == JUSHELL_MODE_CONFIGURATION) {
            render_root = engine->working_path;
        }
    } else {
        path = jushell_engine_resolve_tokens(engine, tokens, path_first,
                                             path_last, &result);
        if (path == NULL) {
            return result;
        }
        jushell_result_destroy(result);
        result = NULL;
        render_root = path;
    }
    tree = engine->mode == JUSHELL_MODE_CONFIGURATION
               ? jushell_commit_context_candidate(engine->commit)
               : jushell_commit_context_committed(engine->commit);
    if (engine->mode == JUSHELL_MODE_CONFIGURATION &&
        style == JUSHELL_RENDER_HIERARCHY &&
        engine->config->tree_renderer == NULL) {
        const char *working = jushell_path_text(engine->working_path);
        size_t working_length = strlen(working);
        char *banner = malloc(working_length + 9);

        if (banner == NULL) {
            jushell_path_destroy(path);
            return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                         "out of memory");
        }
        (void)snprintf(banner, working_length + 9, "[edit %s]\n", working);
        result =
            jushell_engine_write_output(engine, banner, working_length + 8);
        free(banner);
        if (jushell_result_status(result) != JUSHELL_STATUS_OK) {
            jushell_path_destroy(path);
            return result;
        }
        jushell_result_destroy(result);
        result = NULL;
    }
    rendered =
        engine->config->tree_renderer != NULL
            ? engine->config->tree_renderer(
                  engine->config->tree_renderer_context, tree, render_root,
                  style, &length, &result)
            : jushell_render_tree(tree, render_root, style, &length, &result);
    jushell_path_destroy(path);
    if (rendered == NULL) {
        return result != NULL
                   ? result
                   : jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                           "configuration rendering failed");
    }
    jushell_result_destroy(result);
    result = NULL;
    result = jushell_engine_write_output(engine, rendered, length);
    jushell_render_string_destroy(rendered);
    return result;
}

static jushell_result *
jushell_engine_dispatch_core(jushell_engine *engine,
                             const jushell_engine_tokens *tokens) {
    const char *command = tokens->items[0];

    if (strcmp(command, "configure") == 0) {
        return jushell_engine_enter_configuration(engine, tokens, true);
    }
    if (strcmp(command, "edit") == 0) {
        return jushell_engine_enter_configuration(engine, tokens, false);
    }
    if (strcmp(command, "up") == 0) {
        if (engine->mode != JUSHELL_MODE_CONFIGURATION || tokens->count != 1) {
            return jushell_result_create(
                JUSHELL_STATUS_INVALID_COMMAND,
                "up is available only in configuration mode");
        }
        return jushell_engine_ascend(engine);
    }
    if (strcmp(command, "top") == 0) {
        if (engine->mode != JUSHELL_MODE_CONFIGURATION || tokens->count != 1) {
            return jushell_result_create(
                JUSHELL_STATUS_INVALID_COMMAND,
                "top is available only in configuration mode");
        }
        return jushell_engine_top(engine);
    }
    if (strcmp(command, "exit") == 0) {
        if (tokens->count != 1) {
            return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                         "exit does not accept arguments");
        }
        if (engine->mode == JUSHELL_MODE_OPERATIONAL) {
            engine->finished = true;
            return jushell_result_create(JUSHELL_STATUS_OK, "shell exited");
        }
        if (jushell_path_segment_count(engine->working_path) != 0) {
            return jushell_engine_ascend(engine);
        }
        engine->mode = JUSHELL_MODE_OPERATIONAL;
        return jushell_result_create(JUSHELL_STATUS_OK,
                                     "operational mode entered");
    }
    if (strcmp(command, "set") == 0) {
        jushell_path *path;
        jushell_result *path_result = NULL;
        jushell_result *operation_result;

        if (engine->mode != JUSHELL_MODE_CONFIGURATION) {
            return jushell_result_create(
                JUSHELL_STATUS_INVALID_COMMAND,
                "set is available only in configuration mode");
        }
        if (tokens->count < 3) {
            return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                         "set requires a path and value");
        }
        path = jushell_engine_resolve_tokens(engine, tokens, 1,
                                             tokens->count - 1, &path_result);
        if (path == NULL) {
            return path_result;
        }
        jushell_result_destroy(path_result);
        operation_result = jushell_commit_context_set_text(
            engine->commit, path, tokens->items[tokens->count - 1],
            strlen(tokens->items[tokens->count - 1]));
        jushell_path_destroy(path);
        return operation_result;
    }
    if (strcmp(command, "delete") == 0) {
        jushell_path *path;
        jushell_result *path_result = NULL;
        jushell_result *operation_result;

        if (engine->mode != JUSHELL_MODE_CONFIGURATION) {
            return jushell_result_create(
                JUSHELL_STATUS_INVALID_COMMAND,
                "delete is available only in configuration mode");
        }
        if (tokens->count < 2) {
            return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                         "delete requires a path");
        }
        path = jushell_engine_resolve_tokens(engine, tokens, 1, tokens->count,
                                             &path_result);
        if (path == NULL) {
            return path_result;
        }
        jushell_result_destroy(path_result);
        operation_result = jushell_commit_context_delete(engine->commit, path);
        jushell_path_destroy(path);
        return operation_result;
    }
    if (strcmp(command, "show") == 0) {
        return jushell_engine_show(engine, tokens);
    }
    if (strcmp(command, "commit") == 0 || strcmp(command, "discard") == 0) {
        if (engine->mode != JUSHELL_MODE_CONFIGURATION) {
            return jushell_result_create(
                JUSHELL_STATUS_INVALID_COMMAND,
                "command is available only in configuration mode");
        }
        if (tokens->count != 1) {
            return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                         "command does not accept arguments");
        }
        return strcmp(command, "commit") == 0
                   ? jushell_commit_context_commit(engine->commit)
                   : jushell_commit_context_discard(engine->commit);
    }
    if (strcmp(command, "rollback") == 0) {
        if (engine->mode != JUSHELL_MODE_CONFIGURATION) {
            return jushell_result_create(
                JUSHELL_STATUS_INVALID_COMMAND,
                "rollback is available only in configuration mode");
        }
        if (tokens->count == 2) {
            size_t relative;

            if (!jushell_engine_parse_size(tokens->items[1], &relative)) {
                return jushell_result_create(
                    JUSHELL_STATUS_INVALID_COMMAND,
                    "rollback requires a relative revision number");
            }
            return jushell_commit_context_rollback(engine->commit, relative);
        }
        if (tokens->count == 3 && strcmp(tokens->items[1], "id") == 0) {
            uint64_t revision;

            if (!jushell_engine_parse_revision(tokens->items[2], &revision)) {
                return jushell_result_create(
                    JUSHELL_STATUS_INVALID_COMMAND,
                    "rollback id requires a positive revision ID");
            }
            return jushell_commit_context_rollback_to(engine->commit, revision);
        }
        return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                     "rollback requires N or id N");
    }
    return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                 "command is not recognized");
}

static jushell_result *
jushell_engine_run_custom(jushell_engine *engine,
                          const jushell_custom_command_desc *command,
                          const jushell_engine_tokens *tokens) {
    jushell_result *result = jushell_result_create(JUSHELL_STATUS_OK, NULL);
    jushell_status status;
    size_t argument_count = tokens->count - command->path_count;

    if (result == NULL) {
        return jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                     "out of memory");
    }
    if (argument_count > INT_MAX) {
        jushell_result_fail(result, JUSHELL_STATUS_INVALID_COMMAND,
                            "custom command has too many arguments");
        return result;
    }
    status = command->run(
        command->context, engine, (int)argument_count,
        (const char *const *)&tokens->items[command->path_count], result);
    if (status != JUSHELL_STATUS_OK &&
        jushell_result_status(result) == JUSHELL_STATUS_OK) {
        jushell_result_fail(result, status, "custom command failed");
    }
    return result;
}

jushell_engine *jushell_engine_open(const jushell_engine_config *config,
                                    jushell_result **result) {
    jushell_engine *engine;
    jushell_result *open_result = NULL;

    if (result != NULL) {
        *result = NULL;
    }
    if (!jushell_engine_config_valid(config)) {
        if (result != NULL) {
            *result = jushell_result_create(JUSHELL_STATUS_INVALID_VALUE,
                                            "engine configuration is invalid");
        }
        return NULL;
    }
    engine = calloc(1, sizeof(*engine));
    if (engine == NULL) {
        if (result != NULL) {
            *result = jushell_result_create(JUSHELL_STATUS_INTERNAL_ERROR,
                                            "out of memory");
        }
        return NULL;
    }
    engine->commit = jushell_commit_context_open(config->commit, &open_result);
    if (engine->commit == NULL) {
        free(engine);
        if (result != NULL) {
            *result = open_result;
        } else {
            jushell_result_destroy(open_result);
        }
        return NULL;
    }
    jushell_result_destroy(open_result);
    engine->working_path = jushell_path_from_segments(NULL, 0, &open_result);
    if (engine->working_path == NULL) {
        jushell_engine_close(engine);
        if (result != NULL) {
            *result = open_result;
        } else {
            jushell_result_destroy(open_result);
        }
        return NULL;
    }
    jushell_result_destroy(open_result);
    engine->mode = JUSHELL_MODE_OPERATIONAL;
    engine->config = config;
    if (result != NULL) {
        *result =
            jushell_result_create(JUSHELL_STATUS_OK, "shell engine opened");
    }
    return engine;
}

jushell_mode jushell_engine_mode(const jushell_engine *engine) {
    return engine == NULL ? 0 : engine->mode;
}

const jushell_path *jushell_engine_working_path(const jushell_engine *engine) {
    return engine == NULL ? NULL : engine->working_path;
}

jushell_commit_context *jushell_engine_commit_context(jushell_engine *engine) {
    return engine == NULL ? NULL : engine->commit;
}

bool jushell_engine_is_finished(const jushell_engine *engine) {
    return engine == NULL || engine->finished;
}

jushell_result *jushell_engine_execute_line(jushell_engine *engine,
                                            const char *line,
                                            size_t line_length) {
    jushell_engine_tokens tokens = {NULL, 0, 0};
    jushell_result *token_result;
    jushell_result *operation_result = NULL;
    const jushell_custom_command_desc *custom;

    if (engine == NULL) {
        return jushell_result_create(JUSHELL_STATUS_INVALID_VALUE,
                                     "shell engine is required");
    }
    if (engine->finished) {
        return jushell_result_create(JUSHELL_STATUS_INVALID_COMMAND,
                                     "shell has exited");
    }
    token_result =
        jushell_engine_tokenize(line, line == NULL ? 0 : line_length, &tokens);
    if (jushell_result_status(token_result) != JUSHELL_STATUS_OK) {
        jushell_engine_tokens_destroy(&tokens);
        return token_result;
    }
    jushell_result_destroy(token_result);
    if (tokens.count == 0) {
        jushell_engine_tokens_destroy(&tokens);
        return jushell_result_create(JUSHELL_STATUS_OK, "blank input ignored");
    }
    if (jushell_engine_tokens_contain_pipe(&tokens) &&
        !jushell_engine_show_pipe_valid(&tokens)) {
        jushell_engine_tokens_destroy(&tokens);
        return jushell_result_create(
            JUSHELL_STATUS_INVALID_COMMAND,
            "pipe is supported only by show display set");
    }
    if (jushell_engine_is_core_command(&tokens)) {
        operation_result = jushell_engine_dispatch_core(engine, &tokens);
    } else {
        custom = jushell_engine_match_custom(engine, &tokens);
        if (custom == NULL) {
            operation_result = jushell_result_create(
                JUSHELL_STATUS_INVALID_COMMAND, "command is not recognized");
        } else {
            operation_result =
                jushell_engine_run_custom(engine, custom, &tokens);
        }
    }
    jushell_engine_tokens_destroy(&tokens);
    return operation_result;
}

jushell_result *jushell_engine_execute_batch(jushell_engine *engine,
                                             const char *const *lines,
                                             size_t line_count) {
    jushell_result *result;

    if (engine == NULL || (lines == NULL && line_count != 0)) {
        return jushell_result_create(
            JUSHELL_STATUS_INVALID_VALUE,
            "shell engine and batch lines are required");
    }
    for (size_t i = 0; i < line_count; ++i) {
        if (lines[i] == NULL) {
            return jushell_result_create(JUSHELL_STATUS_INVALID_VALUE,
                                         "batch line is null");
        }
        result =
            jushell_engine_execute_line(engine, lines[i], strlen(lines[i]));
        if (jushell_result_status(result) != JUSHELL_STATUS_OK &&
            jushell_result_status(result) != JUSHELL_STATUS_NO_CHANGES) {
            return result;
        }
        jushell_result_destroy(result);
        if (engine->finished) {
            break;
        }
    }
    return jushell_result_create(JUSHELL_STATUS_OK, "batch completed");
}

jushell_result *jushell_engine_run(jushell_engine *engine) {
    if (engine == NULL) {
        return jushell_result_create(JUSHELL_STATUS_INVALID_VALUE,
                                     "shell engine is required");
    }
    while (!engine->finished) {
        const char *prompt = engine->mode == JUSHELL_MODE_CONFIGURATION
                                 ? engine->config->configuration_prompt
                                 : engine->config->operational_prompt;
        const char *line = NULL;
        size_t line_length = 0;
        jushell_io_status io_status;
        jushell_result *result;
        jushell_status operation_status;

        if (prompt == NULL) {
            prompt = engine->mode == JUSHELL_MODE_CONFIGURATION ? "# " : "> ";
        }
        result = jushell_engine_write_output(engine, prompt, strlen(prompt));
        if (jushell_result_status(result) != JUSHELL_STATUS_OK) {
            return result;
        }
        jushell_result_destroy(result);
        io_status = engine->config->read_line(engine->config->read_context,
                                              &line, &line_length);
        if (io_status == JUSHELL_IO_EOF) {
            break;
        }
        if (io_status != JUSHELL_IO_LINE) {
            return jushell_result_create(JUSHELL_STATUS_IO_ERROR,
                                         "host input callback failed");
        }
        result = jushell_engine_execute_line(engine, line, line_length);
        operation_status = jushell_result_status(result);
        if ((operation_status != JUSHELL_STATUS_OK &&
             operation_status != JUSHELL_STATUS_NO_CHANGES) ||
            jushell_result_warning_count(result) != 0) {
            char *rendered;
            size_t rendered_length = 0;
            jushell_result *render_result = NULL;

            rendered = engine->config->result_renderer != NULL
                           ? engine->config->result_renderer(
                                 engine->config->result_renderer_context,
                                 result, &rendered_length, &render_result)
                           : jushell_render_result(result, &rendered_length,
                                                   &render_result);
            jushell_result_destroy(result);
            if (rendered == NULL) {
                return render_result != NULL
                           ? render_result
                           : jushell_result_create(
                                 JUSHELL_STATUS_INTERNAL_ERROR,
                                 "structured result rendering failed");
            }
            jushell_result_destroy(render_result);
            render_result = NULL;
            result =
                jushell_engine_write_output(engine, rendered, rendered_length);
            jushell_render_string_destroy(rendered);
            if (jushell_result_status(result) != JUSHELL_STATUS_OK) {
                return result;
            }
        }
        jushell_result_destroy(result);
    }
    return jushell_result_create(JUSHELL_STATUS_OK,
                                 "interactive shell completed");
}

jushell_result *jushell_engine_recover(jushell_engine *engine) {
    if (engine == NULL) {
        return jushell_result_create(JUSHELL_STATUS_INVALID_VALUE,
                                     "shell engine is required");
    }
    return jushell_commit_context_recover(engine->commit);
}

void jushell_engine_close(jushell_engine *engine) {
    if (engine == NULL) {
        return;
    }
    jushell_commit_context_close(engine->commit);
    jushell_path_destroy(engine->working_path);
    free(engine);
}
#endif

#endif
