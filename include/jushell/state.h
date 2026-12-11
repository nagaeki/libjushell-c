#ifndef JUSHELL_STATE_H
#define JUSHELL_STATE_H

#if defined(JUSHELL_STATE_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include <stddef.h>

#include <jushell/result.h>

typedef struct jushell_state_store jushell_state_store;
typedef struct jushell_state_document jushell_state_document;

/*
 * A State Store owns one writer lock and one State Directory descriptor for
 * its lifetime. Public calls must be serialized by the owning thread.
 */
JUSHELL_PUBLIC jushell_state_store *
jushell_state_store_open(const char *state_directory, jushell_result **result);

/*
 * Document names are single path segments within the State Directory. The
 * returned document owns a copy of the bytes and must be destroyed.
 */
JUSHELL_PUBLIC jushell_state_document *
jushell_state_store_read_document(
    const jushell_state_store *store,
    const char *name,
    jushell_result **result);

/*
 * Reads an immutable Revision document by ID. A missing Revision returns
 * JUSHELL_STATUS_REVISION_NOT_FOUND.
 */
JUSHELL_PUBLIC jushell_state_document *
jushell_state_store_read_revision(
    const jushell_state_store *store,
    uint64_t revision_id,
    jushell_result **result);

/*
 * Returns true when an entry exists. Callers should still use read_document
 * to reject directories, symlinks, and other non-regular files.
 */
JUSHELL_PUBLIC bool
jushell_state_store_document_exists(
    const jushell_state_store *store,
    const char *name,
    jushell_result **result);

JUSHELL_PUBLIC jushell_result *
jushell_state_store_write_document(
    jushell_state_store *store,
    const char *name,
    const void *bytes,
    size_t length);

JUSHELL_PUBLIC jushell_result *
jushell_state_store_remove_document(
    jushell_state_store *store,
    const char *name);

/*
 * Revision files live below revisions/ and use the immutable
 * zero-padded revision identifier as their name.
 */
JUSHELL_PUBLIC jushell_result *
jushell_state_store_write_revision(
    jushell_state_store *store,
    uint64_t revision_id,
    const void *bytes,
    size_t length);

JUSHELL_PUBLIC jushell_result *
jushell_state_store_remove_revision(
    jushell_state_store *store,
    uint64_t revision_id);

JUSHELL_PUBLIC const char *
jushell_state_document_bytes(
    const jushell_state_document *document,
    size_t *length);

JUSHELL_PUBLIC jushell_result *
jushell_state_store_cleanup_temporary_files(jushell_state_store *store);

JUSHELL_PUBLIC void
jushell_state_document_destroy(jushell_state_document *document);

JUSHELL_PUBLIC void
jushell_state_store_close(jushell_state_store *store);

#if defined(JUSHELL_STATE_IMPLEMENTATION) || \
    defined(JUSHELL_IMPLEMENTATION)
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct jushell_state_store {
    int directory_fd;
    int lock_fd;
    unsigned long temporary_sequence;
};

struct jushell_state_document {
    char *bytes;
    size_t length;
};

static jushell_result *
jushell_state_result(jushell_status status, const char *message)
{
    return jushell_result_new(status, message);
}

static bool
jushell_state_document_name_valid(const char *name)
{
    return name != NULL && name[0] != '\0' && strcmp(name, ".") != 0 &&
           strcmp(name, "..") != 0 && strcmp(name, "writer.lock") != 0 &&
           strchr(name, '/') == NULL &&
           strncmp(name, ".jushell-tmp-", 13) != 0;
}

static int
jushell_state_sync_fd(int file)
{
    int status;

    do {
        status = fsync(file);
    } while (status != 0 && errno == EINTR);
    return status;
}

static bool
jushell_state_write_all(int file, const void *bytes, size_t length)
{
    const char *position = bytes;

    while (length != 0) {
        size_t chunk = length > 0x7fffffffU ? 0x7fffffffU : length;
        ssize_t written = write(file, position, chunk);

        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (written == 0) {
            return false;
        }
        position += (size_t)written;
        length -= (size_t)written;
    }
    return true;
}

static bool
jushell_state_destination_is_replaceable(
    const jushell_state_store *store,
    const char *name)
{
    struct stat metadata;

    if (fstatat(
            store->directory_fd,
            name,
            &metadata,
            AT_SYMLINK_NOFOLLOW) != 0) {
        return errno == ENOENT;
    }
    return !S_ISLNK(metadata.st_mode) && S_ISREG(metadata.st_mode);
}

jushell_state_document *
jushell_state_store_read_document(
    const jushell_state_store *store,
    const char *name,
    jushell_result **result)
{
    jushell_state_document *document = NULL;
    struct stat metadata;
    size_t capacity;
    int file = -1;

    if (result != NULL) {
        *result = NULL;
    }
    if (store == NULL || !jushell_state_document_name_valid(name)) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_INVALID_VALUE,
                "state document name is invalid");
        }
        return NULL;
    }
    if (fstatat(
            store->directory_fd,
            name,
            &metadata,
            AT_SYMLINK_NOFOLLOW) != 0) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "state document could not be read");
        }
        return NULL;
    }
    if (S_ISLNK(metadata.st_mode)) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "state document is a symlink");
        }
        return NULL;
    }
    if (!S_ISREG(metadata.st_mode)) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "state document is not a regular file");
        }
        return NULL;
    }

    file = openat(
        store->directory_fd, name, O_RDONLY | O_NOFOLLOW);
    if (file < 0) {
        goto read_error;
    }
    if (fstat(file, &metadata) != 0 || !S_ISREG(metadata.st_mode)) {
        goto read_error;
    }

    document = calloc(1, sizeof(*document));
    if (document == NULL) {
        goto internal_error;
    }
    capacity = metadata.st_size > 0 ? (size_t)metadata.st_size : 1;
    document->bytes = malloc(capacity);
    if (document->bytes == NULL) {
        goto internal_error;
    }

    for (;;) {
        ssize_t amount;

        if (document->length == capacity) {
            size_t new_capacity;
            char *bytes;

            if (capacity > (size_t)-1 / 2) {
                goto internal_error;
            }
            new_capacity = capacity * 2;
            bytes = realloc(document->bytes, new_capacity);
            if (bytes == NULL) {
                goto internal_error;
            }
            document->bytes = bytes;
            capacity = new_capacity;
        }
        amount = read(
            file,
            document->bytes + document->length,
            capacity - document->length);
        if (amount < 0) {
            if (errno == EINTR) {
                continue;
            }
            goto read_error;
        }
        if (amount == 0) {
            break;
        }
        document->length += (size_t)amount;
    }

    if (close(file) != 0) {
        file = -1;
        goto read_error;
    }
    if (result != NULL) {
        *result = jushell_state_result(
            JUSHELL_STATUS_OK, "state document read");
    }
    return document;

internal_error:
    if (file >= 0) {
        (void)close(file);
    }
    jushell_state_document_destroy(document);
    if (result != NULL) {
        *result = jushell_state_result(
            JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
    }
    return NULL;

read_error:
    if (file >= 0) {
        (void)close(file);
    }
    jushell_state_document_destroy(document);
    if (result != NULL) {
        *result = jushell_state_result(
            JUSHELL_STATUS_IO_ERROR, "state document could not be read");
    }
    return NULL;
}

jushell_state_document *
jushell_state_store_read_revision(
    const jushell_state_store *store,
    uint64_t revision_id,
    jushell_result **result)
{
    char name[32];
    struct stat metadata;
    jushell_state_store revision_store;
    jushell_state_document *document;
    int revision_fd;
    int name_length;

    if (result != NULL) {
        *result = NULL;
    }
    if (store == NULL || revision_id == 0) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_INVALID_VALUE,
                "revision document arguments are invalid");
        }
        return NULL;
    }
    revision_fd = openat(
        store->directory_fd,
        "revisions",
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (revision_fd < 0) {
        if (result != NULL) {
            *result = jushell_state_result(
                errno == ENOENT
                    ? JUSHELL_STATUS_REVISION_NOT_FOUND
                    : JUSHELL_STATUS_IO_ERROR,
                errno == ENOENT
                    ? "revision was not found"
                    : "revision directory could not be opened");
        }
        return NULL;
    }
    name_length = snprintf(
        name, sizeof(name), "%020llu.json", (unsigned long long)revision_id);
    if (name_length < 0 || (size_t)name_length >= sizeof(name)) {
        (void)close(revision_fd);
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "revision document name could not be formed");
        }
        return NULL;
    }
    if (fstatat(revision_fd, name, &metadata, AT_SYMLINK_NOFOLLOW) != 0) {
        int saved_errno = errno;

        (void)close(revision_fd);
        if (result != NULL) {
            *result = jushell_state_result(
                saved_errno == ENOENT
                    ? JUSHELL_STATUS_REVISION_NOT_FOUND
                    : JUSHELL_STATUS_IO_ERROR,
                saved_errno == ENOENT
                    ? "revision was not found"
                    : "revision document could not be inspected");
        }
        return NULL;
    }

    memset(&revision_store, 0, sizeof(revision_store));
    revision_store.directory_fd = revision_fd;
    revision_store.lock_fd = -1;
    document = jushell_state_store_read_document(
        &revision_store, name, result);
    (void)close(revision_fd);
    return document;
}

bool
jushell_state_store_document_exists(
    const jushell_state_store *store,
    const char *name,
    jushell_result **result)
{
    struct stat metadata;

    if (result != NULL) {
        *result = NULL;
    }
    if (store == NULL || !jushell_state_document_name_valid(name)) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_INVALID_VALUE,
                "state document name is invalid");
        }
        return false;
    }
    if (fstatat(
            store->directory_fd,
            name,
            &metadata,
            AT_SYMLINK_NOFOLLOW) == 0) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_OK, "state document exists");
        }
        return true;
    }
    if (errno == ENOENT) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_OK, "state document is absent");
        }
        return false;
    }
    if (result != NULL) {
        *result = jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "state document existence could not be determined");
    }
    return false;
}

static jushell_result *
jushell_state_store_write_document_mode(
    jushell_state_store *store,
    const char *name,
    const void *bytes,
    size_t length,
    bool replace)
{
    char temporary_name[96];
    int file = -1;
    int attempt;

    if (store == NULL || !jushell_state_document_name_valid(name) ||
        (bytes == NULL && length != 0)) {
        return jushell_state_result(
            JUSHELL_STATUS_INVALID_VALUE,
            "state document write arguments are invalid");
    }
    if (replace && !jushell_state_destination_is_replaceable(store, name)) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "state document destination is not replaceable");
    }

    for (attempt = 0; attempt < 100; ++attempt) {
        int length_written =
            snprintf(
                temporary_name,
                sizeof(temporary_name),
                ".jushell-tmp-%lld-%lu",
                (long long)getpid(),
                ++store->temporary_sequence);

        if (length_written < 0 ||
            (size_t)length_written >= sizeof(temporary_name)) {
            return jushell_state_result(
                JUSHELL_STATUS_INTERNAL_ERROR,
                "temporary state name could not be formed");
        }
        file = openat(
            store->directory_fd,
            temporary_name,
            O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW,
            0600);
        if (file >= 0 || errno != EEXIST) {
            break;
        }
    }
    if (file < 0 || attempt == 100) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "temporary state file could not be created");
    }
    if (fchmod(file, 0600) != 0) {
        goto write_error;
    }
    if (!jushell_state_write_all(file, bytes, length)) {
        goto write_error;
    }
    if (jushell_state_sync_fd(file) != 0) {
        goto write_error;
    }
    if (close(file) != 0) {
        file = -1;
        goto write_error;
    }
    file = -1;

    if (replace) {
        if (!jushell_state_destination_is_replaceable(store, name)) {
            (void)unlinkat(store->directory_fd, temporary_name, 0);
            return jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "state document destination is not replaceable");
        }
        if (renameat(
                store->directory_fd,
                temporary_name,
                store->directory_fd,
                name) != 0) {
            goto write_error;
        }
    } else {
        if (linkat(
                store->directory_fd,
                temporary_name,
                store->directory_fd,
                name,
                0) != 0) {
            goto write_error;
        }
        if (unlinkat(store->directory_fd, temporary_name, 0) != 0) {
            goto write_error;
        }
    }
    if (jushell_state_sync_fd(store->directory_fd) != 0) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "state directory could not be synced");
    }
    return jushell_state_result(
        JUSHELL_STATUS_OK, "state document written");

write_error:
    if (file >= 0) {
        (void)close(file);
    }
    (void)unlinkat(store->directory_fd, temporary_name, 0);
    return jushell_state_result(
        JUSHELL_STATUS_IO_ERROR, "state document could not be written");
}

jushell_result *
jushell_state_store_write_document(
    jushell_state_store *store,
    const char *name,
    const void *bytes,
    size_t length)
{
    return jushell_state_store_write_document_mode(
        store, name, bytes, length, true);
}

jushell_result *
jushell_state_store_remove_document(
    jushell_state_store *store,
    const char *name)
{
    struct stat metadata;

    if (store == NULL || !jushell_state_document_name_valid(name)) {
        return jushell_state_result(
            JUSHELL_STATUS_INVALID_VALUE,
            "state document removal arguments are invalid");
    }
    if (fstatat(
            store->directory_fd,
            name,
            &metadata,
            AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT) {
            return jushell_state_result(
                JUSHELL_STATUS_OK, "state document is already absent");
        }
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "state document removal could not be prepared");
    }
    if (S_ISLNK(metadata.st_mode) || !S_ISREG(metadata.st_mode)) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "state document is not removable");
    }
    if (unlinkat(store->directory_fd, name, 0) != 0) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "state document could not be removed");
    }
    if (jushell_state_sync_fd(store->directory_fd) != 0) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "state directory could not be synced");
    }
    return jushell_state_result(
        JUSHELL_STATUS_OK, "state document removed");
}

jushell_result *
jushell_state_store_write_revision(
    jushell_state_store *store,
    uint64_t revision_id,
    const void *bytes,
    size_t length)
{
    char name[32];
    struct stat metadata;
    jushell_state_store revision_store;
    jushell_result *result;
    int revision_fd;
    int name_length;

    if (store == NULL || revision_id == 0 ||
        (bytes == NULL && length != 0)) {
        return jushell_state_result(
            JUSHELL_STATUS_INVALID_VALUE,
            "revision document arguments are invalid");
    }
    if (fstatat(
            store->directory_fd,
            "revisions",
            &metadata,
            AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno != ENOENT) {
            return jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "revision directory could not be inspected");
        }
        if (mkdirat(store->directory_fd, "revisions", 0700) != 0) {
            return jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "revision directory could not be created");
        }
        if (jushell_state_sync_fd(store->directory_fd) != 0) {
            return jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "state directory could not be synced");
        }
    } else if (S_ISLNK(metadata.st_mode) || !S_ISDIR(metadata.st_mode)) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "revision directory is not a directory");
    }
    revision_fd = openat(
        store->directory_fd,
        "revisions",
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (revision_fd < 0) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "revision directory could not be opened");
    }
    name_length = snprintf(
        name, sizeof(name), "%020llu.json", (unsigned long long)revision_id);
    if (name_length < 0 || (size_t)name_length >= sizeof(name)) {
        (void)close(revision_fd);
        return jushell_state_result(
            JUSHELL_STATUS_INTERNAL_ERROR,
            "revision document name could not be formed");
    }
    memset(&revision_store, 0, sizeof(revision_store));
    revision_store.directory_fd = revision_fd;
    revision_store.lock_fd = -1;
    result = jushell_state_store_write_document_mode(
        &revision_store, name, bytes, length, false);
    (void)close(revision_fd);
    return result;
}

jushell_result *
jushell_state_store_remove_revision(
    jushell_state_store *store,
    uint64_t revision_id)
{
    char name[32];
    struct stat metadata;
    int revision_fd;
    int name_length;

    if (store == NULL || revision_id == 0) {
        return jushell_state_result(
            JUSHELL_STATUS_INVALID_VALUE,
            "revision document removal arguments are invalid");
    }
    revision_fd = openat(
        store->directory_fd,
        "revisions",
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (revision_fd < 0) {
        return jushell_state_result(
            errno == ENOENT
                ? JUSHELL_STATUS_OK
                : JUSHELL_STATUS_IO_ERROR,
            errno == ENOENT
                ? "revision directory is absent"
                : "revision directory could not be opened");
    }
    name_length = snprintf(
        name, sizeof(name), "%020llu.json", (unsigned long long)revision_id);
    if (name_length < 0 || (size_t)name_length >= sizeof(name)) {
        (void)close(revision_fd);
        return jushell_state_result(
            JUSHELL_STATUS_INTERNAL_ERROR,
            "revision document name could not be formed");
    }
    if (fstatat(revision_fd, name, &metadata, AT_SYMLINK_NOFOLLOW) != 0) {
        int saved_errno = errno;

        (void)close(revision_fd);
        return jushell_state_result(
            saved_errno == ENOENT
                ? JUSHELL_STATUS_OK
                : JUSHELL_STATUS_IO_ERROR,
            saved_errno == ENOENT
                ? "revision document is already absent"
                : "revision document could not be inspected");
    }
    if (S_ISLNK(metadata.st_mode) || !S_ISREG(metadata.st_mode)) {
        (void)close(revision_fd);
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "revision document is not removable");
    }
    if (unlinkat(revision_fd, name, 0) != 0) {
        (void)close(revision_fd);
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "revision document could not be removed");
    }
    if (jushell_state_sync_fd(revision_fd) != 0) {
        (void)close(revision_fd);
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "revision directory could not be synced");
    }
    (void)close(revision_fd);
    return jushell_state_result(
        JUSHELL_STATUS_OK, "revision document removed");
}

jushell_result *
jushell_state_store_cleanup_temporary_files(jushell_state_store *store)
{
    struct stat metadata;
    struct dirent *entry;
    DIR *directory;
    int directory_fd;
    int read_error;
    int close_status;

    if (store == NULL) {
        return jushell_state_result(
            JUSHELL_STATUS_INVALID_VALUE, "state store is required");
    }
    if (fstatat(
            store->directory_fd,
            "pending.json",
            &metadata,
            AT_SYMLINK_NOFOLLOW) == 0) {
        return jushell_state_result(
            JUSHELL_STATUS_OK,
            "temporary state cleanup is deferred by a pending commit");
    }
    if (errno != ENOENT) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "temporary state cleanup failed");
    }

    directory_fd = openat(
        store->directory_fd,
        ".",
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (directory_fd < 0) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "temporary state cleanup failed");
    }
    directory = fdopendir(directory_fd);
    if (directory == NULL) {
        (void)close(directory_fd);
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "temporary state cleanup failed");
    }

    errno = 0;
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, ".jushell-tmp-", 13) != 0) {
            continue;
        }
        if (unlinkat(
                store->directory_fd, entry->d_name, 0) != 0) {
            (void)closedir(directory);
            return jushell_state_result(
                JUSHELL_STATUS_IO_ERROR,
                "temporary state cleanup failed");
        }
        errno = 0;
    }
    read_error = errno;
    close_status = closedir(directory);
    if (read_error != 0 || close_status != 0) {
        return jushell_state_result(
            JUSHELL_STATUS_IO_ERROR,
            "temporary state cleanup failed");
    }
    return jushell_state_result(
        JUSHELL_STATUS_OK, "temporary state cleanup completed");
}

const char *
jushell_state_document_bytes(
    const jushell_state_document *document,
    size_t *length)
{
    if (document == NULL) {
        if (length != NULL) {
            *length = 0;
        }
        return NULL;
    }
    if (length != NULL) {
        *length = document->length;
    }
    return document->bytes;
}

void
jushell_state_document_destroy(jushell_state_document *document)
{
    if (document == NULL) {
        return;
    }
    free(document->bytes);
    free(document);
}

jushell_state_store *
jushell_state_store_open(const char *state_directory, jushell_result **result)
{
    jushell_state_store *store;
    struct stat metadata;
    struct flock lock;
    bool created = false;

    if (result != NULL) {
        *result = NULL;
    }
    if (state_directory == NULL || state_directory[0] == '\0') {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_INVALID_VALUE,
                "state directory path is required");
        }
        return NULL;
    }

    store = calloc(1, sizeof(*store));
    if (store == NULL) {
        if (result != NULL) {
            *result = jushell_state_result(
                JUSHELL_STATUS_INTERNAL_ERROR, "out of memory");
        }
        return NULL;
    }
    store->directory_fd = -1;
    store->lock_fd = -1;

    if (mkdir(state_directory, 0700) == 0) {
        created = true;
    } else if (errno != EEXIST) {
        goto io_error;
    }
    if (created && chmod(state_directory, 0700) != 0) {
        goto io_error;
    }
    store->directory_fd =
        open(state_directory, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (store->directory_fd < 0) {
        goto io_error;
    }
    if (fstat(store->directory_fd, &metadata) != 0 ||
        !S_ISDIR(metadata.st_mode)) {
        goto io_error;
    }

    store->lock_fd = openat(
        store->directory_fd,
        "writer.lock",
        O_RDWR | O_CREAT | O_NOFOLLOW,
        0600);
    if (store->lock_fd < 0) {
        goto io_error;
    }
    if (fstat(store->lock_fd, &metadata) != 0 ||
        !S_ISREG(metadata.st_mode)) {
        goto io_error;
    }
    if (fchmod(store->lock_fd, 0600) != 0) {
        goto io_error;
    }

    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    if (fcntl(store->lock_fd, F_SETLK, &lock) != 0) {
        if (errno == EACCES || errno == EAGAIN) {
            jushell_state_store_close(store);
            if (result != NULL) {
                *result = jushell_state_result(
                    JUSHELL_STATUS_STATE_LOCKED,
                    "state store is already locked");
            }
            return NULL;
        }
        goto io_error;
    }

    if (result != NULL) {
        *result = jushell_state_result(
            JUSHELL_STATUS_OK, "state store opened");
    }
    return store;

io_error:
    jushell_state_store_close(store);
    if (result != NULL) {
        *result = jushell_state_result(
            JUSHELL_STATUS_IO_ERROR, "state directory could not be opened");
    }
    return NULL;
}

void
jushell_state_store_close(jushell_state_store *store)
{
    if (store == NULL) {
        return;
    }
    if (store->lock_fd >= 0) {
        (void)close(store->lock_fd);
    }
    if (store->directory_fd >= 0) {
        (void)close(store->directory_fd);
    }
    free(store);
}
#endif

#endif
