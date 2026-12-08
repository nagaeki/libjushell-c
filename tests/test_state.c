#include <jushell/state.h>

#include <dirent.h>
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

static void
test_open_creates_private_directory_and_lock(void)
{
    char parent_template[] = "/tmp/jushell-state-test-XXXXXX";
    char state_directory[1024];
    char lock_path[1024];
    struct stat metadata;
    jushell_result *result = NULL;
    jushell_state_store *store;
    char *parent = mkdtemp(parent_template);

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        lock_path, sizeof(lock_path), "%s/writer.lock", state_directory);

    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(stat(state_directory, &metadata) == 0);
    CHECK((metadata.st_mode & 0777u) == 0700u);
    CHECK(stat(lock_path, &metadata) == 0);
    CHECK(S_ISREG(metadata.st_mode));
    CHECK((metadata.st_mode & 0777u) == 0600u);

    jushell_state_store_close(store);
    CHECK(stat(lock_path, &metadata) == 0);
    jushell_result_destroy(result);
    remove_state_directory(parent, state_directory);
}

static jushell_status
open_state_in_child(const char *state_directory)
{
    int pipe_fds[2];
    pid_t child;
    jushell_status status = JUSHELL_STATUS_INTERNAL_ERROR;

    CHECK(pipe(pipe_fds) == 0);
    child = fork();
    CHECK(child >= 0);
    if (child == 0) {
        jushell_result *result = NULL;
        jushell_state_store *store;
        int status_value;

        (void)close(pipe_fds[0]);
        store = jushell_state_store_open(state_directory, &result);
        status_value =
            store == NULL ? (int)jushell_result_status(result)
                          : (int)JUSHELL_STATUS_OK;
        jushell_state_store_close(store);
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
test_writer_lock_is_exclusive_and_released_on_close(void)
{
    char parent_template[] = "/tmp/jushell-state-test-XXXXXX";
    char state_directory[1024];
    jushell_result *result = NULL;
    jushell_state_store *store;
    char *parent = mkdtemp(parent_template);

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    CHECK(open_state_in_child(state_directory) ==
          JUSHELL_STATUS_STATE_LOCKED);

    jushell_state_store_close(store);
    result = NULL;
    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);

    jushell_state_store_close(store);
    jushell_result_destroy(result);
    remove_state_directory(parent, state_directory);
}

static void
write_fixture_file(const char *path, const void *bytes, size_t length)
{
    int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

    CHECK(file >= 0);
    if (file >= 0) {
        CHECK(write(file, bytes, length) == (ssize_t)length);
        CHECK(close(file) == 0);
    }
}

static bool
file_equals(const char *path, const void *expected, size_t expected_length)
{
    char bytes[64];
    size_t length = 0;
    int file = open(path, O_RDONLY);
    bool matches = false;

    if (file < 0 || expected_length > sizeof(bytes)) {
        if (file >= 0) {
            (void)close(file);
        }
        return false;
    }
    for (;;) {
        ssize_t amount = read(file, bytes + length, sizeof(bytes) - length);

        if (amount < 0) {
            break;
        }
        if (amount == 0) {
            matches = length == expected_length &&
                      memcmp(bytes, expected, length) == 0;
            break;
        }
        length += (size_t)amount;
        if (length == sizeof(bytes)) {
            break;
        }
    }
    (void)close(file);
    return matches;
}

static bool
has_temporary_artifact(const char *state_directory)
{
    DIR *directory = opendir(state_directory);
    struct dirent *entry;
    bool found = false;

    if (directory == NULL) {
        return true;
    }
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, ".jushell-tmp-", 13) == 0) {
            found = true;
            break;
        }
    }
    (void)closedir(directory);
    return found;
}

static bool
path_exists(const char *path)
{
    struct stat metadata;

    return lstat(path, &metadata) == 0;
}

static void
test_document_persists_across_atomic_replacement(void)
{
    static const char first[] = "first candidate";
    static const char replacement[] = "replacement candidate";
    char parent_template[] = "/tmp/jushell-state-test-XXXXXX";
    char state_directory[1024];
    jushell_result *result = NULL;
    jushell_state_store *store;
    jushell_state_document *document;
    const char *bytes;
    size_t length = 0;
    char *parent = mkdtemp(parent_template);

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_state_store_write_document(
        store, "candidate.json", first, sizeof(first) - 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = jushell_state_store_write_document(
        store, "candidate.json", replacement, sizeof(replacement) - 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(!has_temporary_artifact(state_directory));
    {
        char document_path[1024];
        struct stat metadata;

        (void)snprintf(
            document_path,
            sizeof(document_path),
            "%s/candidate.json",
            state_directory);
        CHECK(stat(document_path, &metadata) == 0);
        CHECK(S_ISREG(metadata.st_mode));
        CHECK((metadata.st_mode & 0777u) == 0600u);
    }

    result = NULL;
    document =
        jushell_state_store_read_document(store, "candidate.json", &result);
    CHECK(document != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    bytes = jushell_state_document_bytes(document, &length);
    CHECK(bytes != NULL);
    CHECK(length == sizeof(replacement) - 1);
    CHECK(memcmp(bytes, replacement, length) == 0);
    jushell_result_destroy(result);
    jushell_state_document_destroy(document);

    jushell_state_store_close(store);
    result = NULL;
    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);

    result = NULL;
    document =
        jushell_state_store_read_document(store, "candidate.json", &result);
    CHECK(document != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    bytes = jushell_state_document_bytes(document, &length);
    CHECK(bytes != NULL);
    CHECK(length == sizeof(replacement) - 1);
    CHECK(memcmp(bytes, replacement, length) == 0);
    jushell_result_destroy(result);
    jushell_state_document_destroy(document);

    jushell_state_store_close(store);
    remove_state_directory(parent, state_directory);
}

static void
test_symlinks_and_missing_documents_are_deterministic_errors(void)
{
    static const char outside_contents[] = "outside";
    char parent_template[] = "/tmp/jushell-state-test-XXXXXX";
    char state_directory[1024];
    char outside_path[1024];
    char link_path[1024];
    jushell_result *result = NULL;
    jushell_state_store *store;
    jushell_state_document *document;
    char *parent = mkdtemp(parent_template);

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        outside_path, sizeof(outside_path), "%s/outside.txt", parent);
    (void)snprintf(
        link_path, sizeof(link_path), "%s/link.json", state_directory);
    write_fixture_file(
        outside_path, outside_contents, sizeof(outside_contents) - 1);

    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    CHECK(symlink(outside_path, link_path) == 0);

    result = NULL;
    document =
        jushell_state_store_read_document(store, "link.json", &result);
    CHECK(document == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_IO_ERROR);
    CHECK(jushell_result_message(result) != NULL);
    CHECK(strcmp(jushell_result_message(result),
                 "state document is a symlink") == 0);
    jushell_result_destroy(result);

    result = jushell_state_store_write_document(
        store, "link.json", "replacement", 11);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_IO_ERROR);
    CHECK(jushell_result_message(result) != NULL);
    CHECK(strcmp(jushell_result_message(result),
                 "state document destination is not replaceable") == 0);
    jushell_result_destroy(result);
    CHECK(file_equals(
        outside_path, outside_contents, sizeof(outside_contents) - 1));

    result = NULL;
    document =
        jushell_state_store_read_document(store, "missing.json", &result);
    CHECK(document == NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_IO_ERROR);
    CHECK(jushell_result_message(result) != NULL);
    CHECK(strcmp(jushell_result_message(result),
                 "state document could not be read") == 0);
    jushell_result_destroy(result);

    result = jushell_state_store_write_document(
        store, "../outside", "bad", 3);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    jushell_result_destroy(result);

    jushell_state_store_close(store);
    remove_state_directory(parent, state_directory);
    (void)unlink(outside_path);
    (void)rmdir(parent);
}

static void
test_temporary_cleanup_is_safe_and_reports_failures(void)
{
    static const char pending[] = "pending";
    char parent_template[] = "/tmp/jushell-state-test-XXXXXX";
    char state_directory[1024];
    char stale_path[1024];
    char failure_path[1024];
    jushell_result *result = NULL;
    jushell_state_store *store;
    char *parent = mkdtemp(parent_template);

    CHECK(parent != NULL);
    if (parent == NULL) {
        return;
    }
    (void)snprintf(
        state_directory, sizeof(state_directory), "%s/state", parent);
    (void)snprintf(
        stale_path,
        sizeof(stale_path),
        "%s/.jushell-tmp-stale",
        state_directory);
    (void)snprintf(
        failure_path,
        sizeof(failure_path),
        "%s/.jushell-tmp-failure",
        state_directory);

    store = jushell_state_store_open(state_directory, &result);
    CHECK(store != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    result = jushell_state_store_write_document(
        store, "pending.json", pending, sizeof(pending) - 1);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    jushell_result_destroy(result);
    write_fixture_file(stale_path, "stale", 5);

    result = jushell_state_store_cleanup_temporary_files(store);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(path_exists(stale_path));
    jushell_result_destroy(result);

    {
        char pending_path[1024];
        (void)snprintf(
            pending_path,
            sizeof(pending_path),
            "%s/pending.json",
            state_directory);
        CHECK(unlink(pending_path) == 0);
    }
    result = jushell_state_store_cleanup_temporary_files(store);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_OK);
    CHECK(!path_exists(stale_path));
    jushell_result_destroy(result);

    write_fixture_file(failure_path, "keep", 4);
    CHECK(chmod(state_directory, 0500) == 0);
    result = jushell_state_store_cleanup_temporary_files(store);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_IO_ERROR);
    CHECK(jushell_result_message(result) != NULL);
    CHECK(strcmp(
              jushell_result_message(result),
              "temporary state cleanup failed") == 0);
    CHECK(path_exists(failure_path));
    jushell_result_destroy(result);
    CHECK(chmod(state_directory, 0700) == 0);
    CHECK(unlink(failure_path) == 0);

    jushell_state_store_close(store);
    remove_state_directory(parent, state_directory);
}

int
main(void)
{
    test_open_creates_private_directory_and_lock();
    test_writer_lock_is_exclusive_and_released_on_close();
    test_document_persists_across_atomic_replacement();
    test_symlinks_and_missing_documents_are_deterministic_errors();
    test_temporary_cleanup_is_safe_and_reports_failures();
    if (failures != 0) {
        fprintf(stderr, "%d state check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
