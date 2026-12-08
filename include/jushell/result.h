#ifndef JUSHELL_RESULT_H
#define JUSHELL_RESULT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__) || defined(__clang__)
#define JUSHELL_PUBLIC __attribute__((visibility("default")))
#else
#define JUSHELL_PUBLIC
#endif

#define JUSHELL_ABI_VERSION 1u

typedef struct jushell_path jushell_path;
typedef struct jushell_value jushell_value;
typedef struct jushell_result jushell_result;

typedef enum jushell_status {
    JUSHELL_STATUS_OK = 1,
    JUSHELL_STATUS_NO_CHANGES = 2,
    JUSHELL_STATUS_INVALID_COMMAND = 3,
    JUSHELL_STATUS_INVALID_PATH = 4,
    JUSHELL_STATUS_INVALID_VALUE = 5,
    JUSHELL_STATUS_VALIDATION_FAILED = 6,
    JUSHELL_STATUS_IO_ERROR = 7,
    JUSHELL_STATUS_STATE_LOCKED = 8,
    JUSHELL_STATUS_STATE_CORRUPT = 9,
    JUSHELL_STATUS_UNSUPPORTED_STATE_VERSION = 10,
    JUSHELL_STATUS_APPLY_FAILED = 11,
    JUSHELL_STATUS_RECOVERY_REQUIRED = 12,
    JUSHELL_STATUS_REVISION_NOT_FOUND = 13,
    JUSHELL_STATUS_INTERNAL_ERROR = 14
} jushell_status;

JUSHELL_PUBLIC jushell_status
jushell_result_status(const jushell_result *result);

JUSHELL_PUBLIC jushell_result *
jushell_result_create(
    jushell_status status,
    const char *message);

JUSHELL_PUBLIC const char *
jushell_result_message(const jushell_result *result);

JUSHELL_PUBLIC const char *
jushell_result_path(const jushell_result *result);

JUSHELL_PUBLIC size_t
jushell_result_warning_count(const jushell_result *result);

JUSHELL_PUBLIC const char *
jushell_result_warning(const jushell_result *result, size_t index);

JUSHELL_PUBLIC void
jushell_result_fail(
    jushell_result *result,
    jushell_status status,
    const char *message);

JUSHELL_PUBLIC bool
jushell_result_add_warning(jushell_result *result, const char *warning);

JUSHELL_PUBLIC bool
jushell_result_set_path(jushell_result *result, const char *path);

JUSHELL_PUBLIC void
jushell_result_destroy(jushell_result *result);

#if defined(JUSHELL_RESULT_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#include <stdlib.h>
#include <string.h>

struct jushell_result {
    jushell_status status;
    char *message;
    char *path;
    char **warnings;
    size_t warning_count;
    size_t warning_capacity;
};

static void
jushell_result_clear(jushell_result *result)
{
    if (result == NULL) {
        return;
    }
    free(result->message);
    free(result->path);
    for (size_t i = 0; i < result->warning_count; ++i) {
        free(result->warnings[i]);
    }
    free(result->warnings);
    free(result);
}

static jushell_result *
jushell_result_new(jushell_status status, const char *message)
{
    jushell_result *result = calloc(1, sizeof(*result));
    if (result == NULL) {
        return NULL;
    }
    result->status = status;
    if (message != NULL) {
        size_t length = strlen(message);
        result->message = malloc(length + 1);
        if (result->message == NULL) {
            free(result);
            return NULL;
        }
        memcpy(result->message, message, length + 1);
    }
    return result;
}

static bool
jushell_result_set_path_owned(jushell_result *result, const char *path)
{
    char *copy = NULL;
    if (result == NULL) {
        return false;
    }
    if (path != NULL) {
        size_t length = strlen(path);
        copy = malloc(length + 1);
        if (copy == NULL) {
            return false;
        }
        memcpy(copy, path, length + 1);
    }
    free(result->path);
    result->path = copy;
    return true;
}

jushell_status
jushell_result_status(const jushell_result *result)
{
    return result == NULL ? JUSHELL_STATUS_INTERNAL_ERROR : result->status;
}

jushell_result *
jushell_result_create(
    jushell_status status,
    const char *message)
{
    return jushell_result_new(status, message);
}

const char *
jushell_result_message(const jushell_result *result)
{
    return result == NULL ? NULL : result->message;
}

const char *
jushell_result_path(const jushell_result *result)
{
    return result == NULL ? NULL : result->path;
}

size_t
jushell_result_warning_count(const jushell_result *result)
{
    return result == NULL ? 0 : result->warning_count;
}

const char *
jushell_result_warning(const jushell_result *result, size_t index)
{
    if (result == NULL || index >= result->warning_count) {
        return NULL;
    }
    return result->warnings[index];
}

void
jushell_result_fail(
    jushell_result *result,
    jushell_status status,
    const char *message)
{
    char *copy = NULL;
    if (result == NULL) {
        return;
    }
    if (message != NULL) {
        size_t length = strlen(message);
        copy = malloc(length + 1);
        if (copy == NULL) {
            result->status = JUSHELL_STATUS_INTERNAL_ERROR;
            return;
        }
        memcpy(copy, message, length + 1);
    }
    free(result->message);
    result->message = copy;
    result->status = status;
}

bool
jushell_result_add_warning(jushell_result *result, const char *warning)
{
    char *copy;
    char **warnings;
    size_t length;
    if (result == NULL || warning == NULL) {
        return false;
    }
    if (result->warning_count == result->warning_capacity) {
        size_t capacity =
            result->warning_capacity == 0 ? 4 : result->warning_capacity * 2;
        warnings = realloc(result->warnings, capacity * sizeof(*warnings));
        if (warnings == NULL) {
            return false;
        }
        result->warnings = warnings;
        result->warning_capacity = capacity;
    }
    length = strlen(warning);
    copy = malloc(length + 1);
    if (copy == NULL) {
        return false;
    }
    memcpy(copy, warning, length + 1);
    result->warnings[result->warning_count++] = copy;
    return true;
}

bool
jushell_result_set_path(jushell_result *result, const char *path)
{
    return jushell_result_set_path_owned(result, path);
}

void
jushell_result_destroy(jushell_result *result)
{
    jushell_result_clear(result);
}
#endif

#endif
