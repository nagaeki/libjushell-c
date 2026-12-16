# libjushell-c — v1 Implementation Specification

## Status

- Design status: modular architecture defined; ready for implementation planning
- Deliverable for this milestone: documentation only
- Primary implementation language: C99
- Primary platform: POSIX systems, with Linux as the supported production target
- Repository boundary: standalone, reusable library

## Summary

`libjushell-c` is a reusable command shell engine for applications that expose a
hierarchical configuration model. It owns the interaction flow from command
input through editing, candidate validation, commit, revision history, rollback,
and exit.

A consumer defines a typed configuration schema and shell command set, then
supplies application callbacks. The library owns a generic configuration tree,
the candidate state, durable committed revisions, and the shell modes. It does
not understand domain objects such as interfaces, firewall filters, routes, or
daemons.

The implementation is organized as a suite of single-header component modules.
Consumers may use the complete shell engine, or compose lower-level tree, state,
revision, and commit APIs directly from another command frontend.

The library has no backend transport. When a consumer needs to update an
external system, it does so through the commit apply callback while the Commit
Context coordinates durable library state and recovery.

## Goals

- Provide a reusable, embeddable shell for hierarchical configuration tools.
- Make consumer-defined configuration structure, shell commands, and callbacks
  the primary extension mechanism.
- Allow tree, persistence, revision, commit, rendering, and shell responsibilities
  to be used independently without first creating a Shell Engine.
- Keep each component's declarations and guarded implementation in one installed
  header, without a per-component header/source-file pair.
- Preserve edits across process restarts without requiring consumers to
  implement candidate persistence.
- Provide deterministic, crash-safe committed revisions and rollback.
- Expose a stable C interface without leaking `json-c` or other implementation
  types into public declarations or ABI.
- Keep terminal I/O, rendering, domain validation, and backend application
  replaceable by the consumer.
- Provide behavior that can be reproduced by a future implementation in another
  language without changing the public semantic contract.

## Non-goals

- Junos command, XML, RPC, or output compatibility.
- Network, firewall, routing, interface, or daemon management.
- A backend client or wire protocol.
- Built-in terminal line editing, raw-mode handling, or readline integration.
- Asynchronous callbacks or an event loop.
- Multiple concurrent writers to one state directory.
- Thread safety for a single Shell Engine, Commit Context, State Store, or Tree.
- Plugins beyond the C descriptor and callback contract.
- Windows support.
- Automatic migration of state files between formats.
- `insert`, `move`, `load`, `commit confirmed`, or general pipeline support in
  v1.
- Licensing, distribution, or a public release commitment.

## Naming and Package

The repository/package identity is `libjushell-c`. Public artifacts use the
base name `jushell`:

- umbrella header: `<jushell/jushell.h>`;
- component headers: `<jushell/result.h>`, `<jushell/schema.h>`,
  `<jushell/tree.h>`, `<jushell/state.h>`, `<jushell/revision.h>`,
  `<jushell/commit.h>`, `<jushell/render.h>`, and `<jushell/shell.h>`;
- shared library: `libjushell.so` with an ELF platform version;
- optional static library: `libjushell.a`;
- linker flag: `-ljushell`;
- public symbol prefix: `jushell_`;
- pkg-config module: `libjushell-c`;
- CMake package: `jushell-c`;
- CMake imported target: `jushell::jushell`.

The first target release version is `0.1.0`, following Semantic Versioning.
The package release version is independent of the public ABI version and the
persisted JSON format version.

The public ABI version starts at 1. Installed component APIs, not only the shell
engine API, are part of that stable ABI. Versioned descriptor structures and
opaque handles are used to permit compatible growth without exposing internal
layout.

## Core Concepts

### Consumer

A **Consumer** is the application embedding the library. It owns domain state,
declares the Configuration Schema and Shell Command Set, implements domain
operations, provides host I/O when using the Shell Engine, and decides how
external side effects are applied or compensated.

### Shell Engine

A **Shell Engine** is the convenience façade over the component APIs. It owns
shell mode, working path, host interaction, command dispatch, and an associated
Commit Context.

Each Shell Engine or Commit Context is owned by one thread. Public calls on one
such object must be serialized by that owner. Separate objects are independent
except that a State Directory permits only one active writer process.

### Shell Frontend

A **Shell Frontend** parses command lines, dispatches the fixed shell vocabulary,
matches Custom Commands, and manages Operational Mode and Configuration Mode.
It is distinct from a general-purpose or platform CLI.

### Configuration Schema

A **Configuration Schema** is the typed hierarchy declared by the consumer. It
defines valid configuration paths, node forms, and leaf types. It is static C
data and is not mutated by the library.

### Shell Command Set

A **Shell Command Set** is the fixed core vocabulary plus the Custom Commands
available in each mode. It is consumed by the Shell Frontend and is separate
from the Configuration Schema.

### State Store

A **State Store** is a reusable storage component that owns the State Directory
layout, writer lock, atomic file operations, and stale temporary-file cleanup.

### Configuration Tree

A **Configuration Tree** is the generic data instance that conforms to the
Configuration Schema. It contains objects, maps, named ordered lists, and typed
leaves. It contains no domain-specific behavior.

### Candidate

A **Candidate** is the mutable configuration tree being edited. It is persisted
independently from committed state and survives clean exit and process restart.

### Committed Configuration

The **Committed Configuration** is the configuration named by the current
revision. A new state directory has a virtual empty root configuration and no
current revision until its first successful commit.

### Revision

A **Revision** is an immutable committed Configuration Tree plus revision
metadata. Revision IDs are positive, monotonically increasing sequence numbers
and are never reused.

### Commit

A **Commit** validates the Candidate, invokes the consumer apply operation, and
publishes a new Revision and Committed Configuration. Committing a clean
Candidate is a successful no-op and does not create a Revision.

### Commit Context

A **Commit Context** is a reusable object that owns the durable Candidate,
Committed Configuration, Revision History, and commit transaction lifecycle. It
can be used without a Shell Engine.

### Revision History

**Revision History** is the retained, newest-first collection of Revisions
available for inspection and rollback.

### Apply Callback and Finalize Callback

The **Apply Callback** performs consumer-owned side effects for a Candidate
being committed. It runs after validation and before the new revision is
published.

The **Finalize Callback** is an optional consumer notification that runs after
the new Revision and Committed Configuration have been durably published.

### Pending Commit

A **Pending Commit** is a durable transaction record indicating that consumer
side effects may have occurred but the library commit did not complete
unambiguously.

A Pending Commit blocks mutation until the consumer resolves it through the
recovery callback. The consumer is responsible for reconciling external side
effects before selecting the recovery outcome.

## Public C API

### Component Modules

The installed API consists of nine public headers. Each component header owns
its declarations and contains its guarded implementation in the same file.
The umbrella header only aggregates the component headers.

| Header | Responsibility | Component dependencies |
| --- | --- | --- |
| `<jushell/result.h>` | Statuses, structured results, diagnostics, and warnings | None |
| `<jushell/schema.h>` | Configuration Schema descriptors, leaf types, and configuration validators | `result.h` |
| `<jushell/tree.h>` | Configuration Tree, paths, values, schema/path resolution, snapshots, and safe in-memory mutations | `result.h`, `schema.h` |
| `<jushell/state.h>` | Public State Store primitive for directory layout, locking, atomic I/O, and cleanup | `result.h` |
| `<jushell/revision.h>` | Revision envelopes, Revision History, retention, checksums, and lookup | `result.h`, `tree.h`, `state.h` |
| `<jushell/commit.h>` | Durable Candidate lifecycle, validation orchestration, apply/finalize, Pending Commit, and recovery | `result.h`, `schema.h`, `tree.h`, `state.h`, `revision.h` |
| `<jushell/render.h>` | Default configuration, result, and history rendering | `result.h`, `tree.h`, `revision.h` |
| `<jushell/shell.h>` | Tokenization, modes, command dispatch, Custom Commands, host I/O, batch execution, and interactive loop | All component modules |
| `<jushell/jushell.h>` | Umbrella include for the complete public API | All component headers |

Dependencies are one-way. Lower-level components must not include
`<jushell/shell.h>` or require a Shell Engine. A consumer may build a different
command frontend around the tree, State Store, Revision, and Commit APIs.

Each component activates its implementation through a corresponding macro:

- `JUSHELL_RESULT_IMPLEMENTATION`;
- `JUSHELL_SCHEMA_IMPLEMENTATION`;
- `JUSHELL_TREE_IMPLEMENTATION`;
- `JUSHELL_STATE_IMPLEMENTATION`;
- `JUSHELL_REVISION_IMPLEMENTATION`;
- `JUSHELL_COMMIT_IMPLEMENTATION`;
- `JUSHELL_RENDER_IMPLEMENTATION`;
- `JUSHELL_SHELL_IMPLEMENTATION`.

Defining `JUSHELL_IMPLEMENTATION` before including `<jushell/jushell.h>` enables
all eight component implementations. A component macro emits only that
component: its declared dependencies must be enabled separately in the same
translation unit or resolved by linking `libjushell`. Exactly one translation
unit may emit each external implementation in a program.

The normal library build uses one implementation translation unit, such as
`src/jushell_impl.c`, containing:

```c
#define JUSHELL_IMPLEMENTATION
#include <jushell/jushell.h>
```

There are no per-component `.c` files or private companion headers.

### ABI Rules

- Declaration-only inclusion of public headers must compile as C99 and must not
  include `json-c` headers.
- Guarded implementation blocks in public headers may include private `json-c`
  and POSIX headers only under an enabled component implementation macro.
- Internal state must not be reachable through public structure layout.
- Public engine, commit-context, State Store, tree, path, result, history,
  transaction, and recovery objects are opaque handles.
- Schema, callback, commit-configuration, and engine-configuration structures
  are public descriptors. Each starts with `abi_version` and `struct_size`
  fields.
- Enum values that cross the ABI are explicitly assigned and are append-only.
- New optional descriptor fields are added only within the structure size or by
  a new ABI version.
- Memory allocated by the library is released through the matching public
  release function. There are no custom allocator hooks in v1.
- The library provides no mutable global state.

### Required Public Types

The component headers expose equivalent definitions for the following concepts.
Each definition lives in the header named by the component map; the umbrella
header includes those definitions without duplicating them.

```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define JUSHELL_ABI_VERSION 1u

typedef struct jushell_engine jushell_engine;
typedef struct jushell_commit_context jushell_commit_context;
typedef struct jushell_state_store jushell_state_store;
typedef struct jushell_tree jushell_tree;
typedef struct jushell_path jushell_path;
typedef struct jushell_value jushell_value;
typedef struct jushell_result jushell_result;
typedef struct jushell_history_entry jushell_history_entry;
typedef struct jushell_pending_commit jushell_pending_commit;

typedef enum jushell_node_kind {
    JUSHELL_NODE_OBJECT = 1,
    JUSHELL_NODE_MAP = 2,
    JUSHELL_NODE_LIST = 3,
    JUSHELL_NODE_LEAF = 4
} jushell_node_kind;

typedef enum jushell_leaf_type {
    JUSHELL_LEAF_STRING = 1,
    JUSHELL_LEAF_INT64 = 2,
    JUSHELL_LEAF_UINT64 = 3,
    JUSHELL_LEAF_DOUBLE = 4,
    JUSHELL_LEAF_BOOL = 5,
    JUSHELL_LEAF_ENUM = 6
} jushell_leaf_type;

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

typedef enum jushell_recovery_decision {
    JUSHELL_RECOVERY_ACCEPT_NEW = 1,
    JUSHELL_RECOVERY_RESTORE_PRIOR = 2
} jushell_recovery_decision;

typedef enum jushell_io_status {
    JUSHELL_IO_LINE = 1,
    JUSHELL_IO_EOF = 2,
    JUSHELL_IO_ERROR = 3
} jushell_io_status;

typedef jushell_io_status (*jushell_read_line_fn)(
    void *context,
    const char **bytes,
    size_t *length);

typedef bool (*jushell_write_fn)(
    void *context,
    const char *bytes,
    size_t length);

typedef jushell_status (*jushell_node_validator_fn)(
    void *context,
    const jushell_path *path,
    const jushell_value *previous,
    const jushell_value *proposed,
    jushell_result *result);

typedef jushell_status (*jushell_map_key_validator_fn)(
    void *context,
    const char *key,
    size_t key_length,
    jushell_result *result);

typedef jushell_status (*jushell_candidate_validator_fn)(
    void *context,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result);

typedef jushell_status (*jushell_custom_command_fn)(
    void *context,
    jushell_engine *engine,
    int argc,
    const char *const *argv,
    jushell_result *result);

typedef jushell_status (*jushell_apply_fn)(
    void *context,
    jushell_commit_context *commit,
    const jushell_tree *candidate,
    const jushell_tree *committed,
    jushell_result *result);

typedef jushell_status (*jushell_finalize_fn)(
    void *context,
    jushell_commit_context *commit,
    uint64_t revision_id,
    jushell_result *result);

typedef jushell_status (*jushell_recovery_fn)(
    void *context,
    jushell_commit_context *commit,
    const jushell_pending_commit *pending,
    jushell_recovery_decision *decision,
    jushell_result *result);
```

The `jushell_custom_command_fn` remains a shell concern and receives
`jushell_engine *`. Apply, finalize, and recovery callbacks receive
`jushell_commit_context *`, allowing the commit component to operate without a
Shell Engine.

### Schema Descriptors

`jushell_node_desc` describes one schema node:

```c
typedef struct jushell_node_desc jushell_node_desc;

struct jushell_node_desc {
    uint32_t abi_version;
    size_t struct_size;
    const char *name;
    jushell_node_kind kind;
    bool required;
    const jushell_node_desc *children;
    size_t child_count;
    const jushell_node_desc *dynamic_child;
    const jushell_node_desc *list_item;
    const char *identity_leaf;
    jushell_leaf_type leaf_type;
    const char *const *enum_values;
    size_t enum_count;
    jushell_node_validator_fn validator;
    void *validator_context;
    jushell_map_key_validator_fn map_key_validator;
    void *map_key_validator_context;
};
```

Unused pointer/count fields are null/zero. Arrays are terminated only by their
explicit counts; callers must not rely on a sentinel.

A custom command descriptor contains an ordered literal token array, token
count, optional help text, a `jushell_custom_command_fn` callback, and a context
pointer. Custom command descriptors and shell command sets belong to
`<jushell/shell.h>`, not `<jushell/schema.h>`.

Configuration Schema rules:

- The schema root is an object.
- Object children have unique, case-sensitive names.
- Map keys are non-empty, case-sensitive tokens and may be checked by a
  consumer key validator.
- A list contains objects only. Each list declares exactly one identity leaf.
- An identity leaf is a required string or enum leaf and must have a non-empty
  value.
- Identity values are unique within their list.
- A leaf has no children.
- Required descendants are checked at commit time, not after every edit.
- v1 does not apply implicit defaults.
- Unknown object fields, map shapes, list item fields, or leaf assignments are
  errors.

### Consumer Callbacks

The public descriptors support these callback categories:

- commit: node validator, map-key validator, and whole-Candidate validator;
- commit: apply, finalize, and pending-commit recovery operations;
- shell: host input and output;
- shell: custom renderer for trees, history, and structured results;
- shell: custom command handler.

The complete callback surface is:

- host input and output;
- optional custom renderer for trees, history, and structured results;
- node validator;
- map-key validator;
- whole-candidate validator;
- custom command handler;
- commit apply callback;
- optional commit finalize callback;
- pending-commit recovery callback.

All callbacks are synchronous. Validation callbacks must not perform external
side effects. Only the apply callback is intended to apply committed domain
state.

Callback failures populate a `jushell_result` with a stable status code,
human-readable message, and configuration path when applicable.

### Commit Configuration

`jushell_commit_config` is the versioned descriptor for using
`<jushell/commit.h>` without a Shell Engine. It contains:

- `abi_version` and `struct_size`;
- the State Directory;
- the root Configuration Schema descriptor;
- the retention limit;
- node, map-key, and whole-Candidate validation callbacks with their contexts;
- apply, finalize, and recovery callbacks with their contexts;
- optional host metadata.

`jushell_commit_context_open` validates the descriptor, opens and owns its State
Store, acquires the writer lock, loads or recovers durable state, and creates a
Commit Context. `jushell_commit_context_close` releases the State Store and its
writer lock. The exact configuration field order and lower-level entry-point
signatures are finalized during implementation without changing these
ownership rules.

### Engine Configuration

`jushell_engine_config` is the versioned descriptor for the complete Shell
Engine façade. It references a `const jushell_commit_config *` by pointer and
adds only shell concerns:

- host I/O callbacks and contexts;
- custom command descriptors for Operational Mode and Configuration Mode;
- prompt and renderer overrides;
- its own `abi_version` and `struct_size`.

The referenced Commit Configuration must remain valid and unchanged for the
lifetime of the engine. The Shell Engine does not own or free the caller-owned
descriptor or its static Configuration Schema.

### Host I/O

The library never reads process-global `stdin`, writes process-global
`stdout`/`stderr`, detects a TTY, or changes terminal modes.

The host supplies:

- a line-read callback that returns a host-owned byte range valid through the
  corresponding command execution, or an EOF/error status;
- an output callback receiving bytes to display;
- optional control over prompt text through rendering configuration.

Default prompts are `> ` in Operational Mode and `# ` in Configuration Mode.
The default configuration renderer displays an `[edit <working-path>]` banner.

### Engine Lifecycle

The public API provides operations equivalent to:

```c
jushell_engine *jushell_engine_open(
    const jushell_engine_config *config,
    jushell_result **result);

void jushell_engine_close(jushell_engine *engine);

jushell_result *jushell_engine_execute_line(
    jushell_engine *engine,
    const char *line,
    size_t line_length);

jushell_result *jushell_engine_execute_batch(
    jushell_engine *engine,
    const char *const *lines,
    size_t line_count);

jushell_result *jushell_engine_run(jushell_engine *engine);
```

`jushell_engine_run` performs the host-I/O-driven interactive loop.
`jushell_engine_execute_line` supports custom frontends and tests.
`jushell_engine_execute_batch` executes supplied logical lines in order.
The interactive loop renders warnings attached to successful results through
the configured result renderer and host output callback.

The result API exposes status, message, path, warnings, structured operation
data, and a commit-recovery indication. The default renderer converts supported
results to display text when no consumer renderer is supplied.

Required result and engine recovery entry points are:

```c
jushell_status jushell_result_status(const jushell_result *result);
const char *jushell_result_message(const jushell_result *result);
void jushell_result_destroy(jushell_result *result);

jushell_result *jushell_engine_recover(
    jushell_engine *engine);
```

Borrowed configuration and path handles supplied by a read accessor remain valid
until the next mutation, recovery, or close of their owning object. A callback
that needs to retain a snapshot across those operations must copy it through a
public snapshot API.

### Commit Component Lifecycle

The commit component provides the same durable state and recovery machinery
without shell parsing or mode management. Its public API provides operations
equivalent to:

```c
jushell_commit_context *jushell_commit_context_open(
    const jushell_commit_config *config,
    jushell_result **result);

void jushell_commit_context_close(jushell_commit_context *commit);

const jushell_tree *jushell_commit_context_candidate(
    const jushell_commit_context *commit);

const jushell_tree *jushell_commit_context_committed(
    const jushell_commit_context *commit);

jushell_result *jushell_commit_context_commit(
    jushell_commit_context *commit);

jushell_result *jushell_commit_context_recover(
    jushell_commit_context *commit);
```

The engine lifecycle wrappers delegate commit, history, rollback, and recovery
operations to this component. A consumer-built frontend uses the same calls and
may add, inspect, and render Candidate edits through the tree and commit APIs
without creating a Shell Engine.

The exact lower-level mutation, history, rollback, and accessor function
signatures are finalized during implementation. They must preserve the module
ownership rules in this specification.

### Tree and Mutation API

`tree.h` exposes safe in-memory tree construction, copying, path resolution,
mutation, and read-only access. These operations do not mark, persist, or
rollback a Candidate. Consumers receive read-only tree snapshots during
validation and apply callbacks.

The commit component wraps accepted Candidate mutations so that they:

- resolve a schema path;
- validate leaf types and list identities;
- invoke node and map-key validators;
- atomically rehydrate the prior Candidate if validation fails;
- persist the accepted Candidate;
- mark the Candidate dirty;
- return the same structured result shape as core commands.

Custom commands may mutate the Candidate only through these commit-owned safe
functions. Direct tree mutations apply only to caller-owned in-memory trees and
cannot bypass Candidate durability.

Public writable node handles are prohibited.

Mutating APIs are disabled while a Pending Commit exists. Read-only inspection
and recovery remain available.

### Callback Reentrancy

All callbacks may use read-only accessors. Only a custom command callback may
use the commit-owned safe Candidate mutation APIs. Validation, apply, finalize,
and recovery callbacks must not mutate the Candidate.

Callbacks may not recursively execute commands, run a batch, commit, open another
engine or Commit Context for the same State Directory, or close/destroy the
object currently invoking them.

## Configuration Schema and State Model

### Node Forms

- **Object:** named, schema-defined children at a fixed path.
- **Map:** a dynamic key followed by one schema-defined child shape.
- **List:** an ordered sequence of schema-shaped object items addressed by an
  identity leaf.
- **Leaf:** one typed scalar.

Leaf types are string, signed 64-bit integer, unsigned 64-bit integer, finite
IEEE-754 double, boolean, and enum.

### Named Ordered Lists

Lists use Junos-like names rather than positional indices:

- setting a new identity appends an item;
- setting an existing identity updates it without changing its position;
- deleting an identity removes that item and preserves the relative order of
  the remaining items;
- duplicate identity insertion is rejected;
- `insert` and `move` are deferred.

### Validation Timing

The following checks happen while handling a mutation:

- schema path resolution;
- value syntax and type conversion;
- map-key syntax and any consumer key validator;
- list identity presence and uniqueness;
- node validator;
- durable Candidate write.

The following checks happen before apply during commit:

- all required schema descendants;
- whole-candidate consumer validation;
- any consumer precondition required by its apply operation.

Immediate validation failures leave the Candidate unchanged.

## Shell Behavior

### Modes

The engine has two modes:

- **Operational Mode:** the entry mode for read-only inspection and custom
  operational commands.
- **Configuration Mode:** the editing mode with a working path and Candidate.

`configure [path]` enters Configuration Mode from Operational Mode at the root
or at the requested path. `edit [path]` from Operational Mode also enters
Configuration Mode. Omitting the path enters Configuration Mode at the root.

`edit <path>` in Configuration Mode navigates to the requested schema path. It
creates missing object, map, and named-list container entries needed for
navigation, persists the resulting Candidate, and leaves required-leaf
validation to commit.

`up` ascends one container level. At the root it returns
`JUSHELL_STATUS_INVALID_PATH` without changing mode or working path. `top`
moves to the configuration root.

In Configuration Mode, `exit` ascends one level when below the root and leaves
Configuration Mode at the root. In Operational Mode, `exit` ends the shell.
Exiting does not discard a dirty Candidate.

### Core Commands

Command names are case-sensitive. v1 supports no command abbreviation.

| Mode | Command | Behavior |
| --- | --- | --- |
| Operational | `configure [path]` | Enter Configuration Mode |
| Operational | `edit [path]` | Enter Configuration Mode, optionally at a path |
| Operational | `show [path]` | Render Committed Configuration |
| Operational | `show history` | Render retained revision history |
| Operational | `exit` | End the shell |
| Configuration | `edit [path]` | Navigate and create missing containers |
| Configuration | `up` | Ascend one container level |
| Configuration | `top` | Navigate to the configuration root |
| Configuration | `set <path> <value>` | Set a leaf, creating required containers and appending a named list item when necessary |
| Configuration | `delete <path>` | Delete a leaf, container, map entry, or named list item |
| Configuration | `show [path]` | Render the Candidate subtree |
| Configuration | `show history` | Render retained revision history |
| Configuration | `rollback N` | Load the Nth prior revision into the Candidate |
| Configuration | `rollback id N` | Load absolute revision ID N into the Candidate |
| Configuration | `discard` | Replace the Candidate with Committed Configuration |
| Configuration | `commit` | Validate, apply, and publish Committed Configuration |
| Configuration | `exit` | Ascend or leave Configuration Mode |

Operational `show [path] | display set` and Configuration
`show [path] | display set` emit flat `set` lines. The path is optional. The
pipe is accepted only in this exact display form; v1 has no general pipeline
language.

`rollback 0` selects Committed Configuration. `rollback 1` selects the previous
retained revision, `rollback 2` selects the one before that, and so on.
Absolute IDs remain stable even after newer commits. A pruned or missing
revision is an error.

Rollback loads a dirty Candidate and does not create, modify, or reorder
Revision history. The operator must inspect and commit the Candidate.

### Input Grammar

One physical input line is one logical command. Blank lines are ignored.
Comments and command separators are not interpreted in v1.

Tokenization rules:

- Unquoted whitespace separates tokens.
- Single-quoted text is literal until the closing single quote.
- Double-quoted text supports `\"` and `\\`; other backslash sequences remain
  literal.
- Outside quotes, backslash escapes the following character.
- Adjacent quoted and unquoted fragments form one token.
- A newline is not permitted inside a token.
- `|` is a token and is valid only in the `show ... | display set` form.
- There is no variable expansion, globbing, command substitution, redirection,
  or shell invocation.

For `set`, the schema walker consumes path tokens until the final value token.
Quoting is required when a space belongs inside one token. A string leaf may
receive an unquoted token containing no whitespace. Numeric, boolean, and enum
leaves must use their canonical scalar spelling.

Custom command paths match literal tokens exactly. Once the full custom command
path matches, the remaining tokens are supplied to its callback as arguments.
Core commands take precedence over custom commands with the same spelling.

### Batch Behavior

Batch execution processes one logical line at a time. It stops at the first
failing command and returns that result. Mutations from earlier successful
commands remain persisted in the Candidate.

### Candidate Durability

The Candidate is atomically persisted after every accepted mutation, including
container creation performed by `edit`. A later open resumes the persisted dirty
Candidate.

`discard` atomically replaces the Candidate with Committed Configuration.
`exit` and process termination do not clear the Candidate.

## Rendering

The library's operational APIs return structured results. The shell and direct
component callers may supply a renderer; otherwise the default renderer is used.

Canonical ordering is:

- object children in schema declaration order;
- map keys in bytewise lexicographic order;
- named ordered-list items in their stored order;
- history entries newest first.

### Default Block Rendering

The default configuration renderer emits hierarchy blocks:

```text
interfaces {
    eth0 {
        family {
            inet;
        }
    }
}
```

Object and map containers use their names followed by braces. A leaf uses its
name followed by its value and a semicolon. A string value always uses
double-quoted JSON-style escaping. Integer, boolean, double, and enum values use
canonical unquoted spellings. A list item renders its identity as the item
container name while preserving stored order.

A `show <path>` result is rendered as a subtree rooted at that path without
discarding its absolute identity in stored JSON.

### Set-Line Rendering

`show [path] | display set` emits canonical, copyable lines in the same order:

```text
set interfaces eth0 family inet
```

All paths are absolute. Tokens that contain whitespace or quoting characters are
escaped according to the input grammar.

### History Rendering

The default `show history` output includes revision ID, RFC 3339 UTC commit
time, parent ID, and a host-metadata summary. Current revision is clearly
marked. The structured history API supplies the full metadata.

## Persistent State

### Directory Layout

The consumer supplies a State Directory through `jushell_commit_config` or the
State Store API. The State Store creates it with mode `0700` when absent and
creates regular files with no group or other permissions.

```text
<state-directory>/
├── current.json
├── candidate.json
├── pending.json
├── writer.lock
└── revisions/
    └── 00000000000000000001.json
```

Files are created lazily:

- `writer.lock` is created when the State Directory is initialized and remains
  as a lock-file anchor; the exclusive record lock is held while a Commit Context
  is open;
- `current.json` exists after the first successful commit;
- `candidate.json` exists after the first accepted Candidate mutation;
- `pending.json` exists during an ambiguous commit;
- `revisions/` contains retained immutable revisions.

All JSON documents contain a top-level `format_version` whose v1 value is `1`.
Unknown state-format versions are rejected with a stable error and are not
migrated automatically.

The Pending Commit reader accepts both v1 envelopes emitted during
implementation: the current `prior_configuration` and
`proposed_configuration` fields, and the earlier single `configuration` field.
For the earlier shape, the prior configuration is reconstructed from the
retained prior Revision; a prior Revision of zero reconstructs the virtual
empty root.

### Current and Revision Documents

`current.json` is an atomic copy of the current revision envelope and
configuration:

```json
{
  "format_version": 1,
  "revision": {
    "id": 7,
    "parent_id": 6,
    "committed_at": "2026-12-04T03:15:00Z",
    "checksum": "<lowercase SHA-256 hex>",
    "metadata": {}
  },
  "configuration": {}
}
```

Revision files use the same envelope. The checksum is SHA-256 over the canonical
configuration JSON without the revision envelope. Canonical JSON uses UTF-8,
no insignificant whitespace, fixed field order, escaped control characters,
sorted map keys, and preserved list order.

Host metadata is an optional JSON object supplied by the consumer through the
public API. `json-c` parses and writes it internally; no `json-c` type appears in
the interface.

### Candidate Document

`candidate.json` records the Candidate configuration and the revision from which
it was loaded:

```json
{
  "format_version": 1,
  "base_revision": 7,
  "configuration": {}
}
```

`base_revision` may be `null` in a new state directory. It identifies the
starting point for consumer display and diagnostics. The parent of a new
revision is always the Revision that was current when commit began.

### Revision Retention

The consumer supplies a positive retention limit when opening the Commit
Context. The default is 50 total committed snapshots, including Committed
Configuration.

After a successful commit, prune the oldest retained revisions until the limit
is satisfied. A retention cleanup failure does not reverse a successful commit;
it returns a warning and is retried after the next successful commit.

Revision IDs are monotonic even after old files are pruned. Relative rollback
numbers refer only to retained revisions relative to current.

### Locking

The Commit Context, through its owned State Store, opens `writer.lock` and takes
a nonblocking exclusive POSIX `fcntl` record lock for its lifetime. A Shell
Engine receives this lock through its Commit Context. Lock contention returns
`JUSHELL_STATUS_STATE_LOCKED`; the library does not wait.

No two Commit Contexts may write one State Directory, whether they are opened
directly or through Shell Engines. Read-only multi-process access is deferred.

### Atomic Writes

Every state file is written through a uniquely named temporary file in the same
directory:

1. create with exclusive permissions;
2. write the complete document;
3. flush and `fsync` the file;
4. atomically rename it over the destination;
5. `fsync` the containing directory.

Temporary files left by a crash may be removed only when no `pending.json`
references them. Symlinks are not followed for state documents.

## Commit Protocol

### Preconditions

A commit requires:

- an open Commit Context with the writer lock;
- no Pending Commit;
- a dirty Candidate;
- successful required-field validation;
- successful whole-candidate validation;
- successful consumer apply callback.

A clean Candidate returns a successful no-changes result without writing a
Revision or invoking apply.

### Sequence

1. Capture Committed Configuration and the dirty Candidate as immutable
   snapshots.
2. Run structural, node, candidate, and consumer validation.
3. Build the next monotonic revision metadata.
4. Atomically write `pending.json` with phase `prepared`, the prior revision,
   proposed revision metadata, Candidate contents, and host metadata.
5. Invoke the apply callback with the Candidate and Committed Configuration.
6. If apply returns a failure other than `JUSHELL_STATUS_RECOVERY_REQUIRED`,
   remove `pending.json`, retain the dirty Candidate, and return
   `JUSHELL_STATUS_APPLY_FAILED`.
7. If apply returns `JUSHELL_STATUS_RECOVERY_REQUIRED`, retain the prepared
   Pending Commit and return `JUSHELL_STATUS_RECOVERY_REQUIRED`.
8. Atomically update `pending.json` to phase `applied`.
9. Write the immutable revision file.
10. Atomically publish `current.json`.
11. Atomically clear the Candidate dirty state.
12. Update the transaction phase to `published`.
13. Invoke the optional finalize callback.
14. Remove `pending.json`.
15. Perform retention cleanup and return success, or a warning if cleanup fails.

The Apply Callback returns `JUSHELL_STATUS_OK` only when all external effects
completed successfully. It returns `JUSHELL_STATUS_RECOVERY_REQUIRED` when
external effects may have begun but their outcome is ambiguous. Any other
non-OK result asserts that no external effects occurred, so the Pending Commit
can be removed and the dirty Candidate retried.

If the process exits or a durable write fails after step 5 begins, a
Pending Commit remains. The library never claims the operation succeeded when
the transaction is ambiguous.

### Pending Commit Recovery

Opening a Commit Context with `pending.json` succeeds in recovery-required mode
so the consumer can inspect state, but mutation, commit, rollback, and discard
are blocked. A Shell Engine also blocks container-creating `edit` commands.

The consumer invokes a public recovery operation. The library loads the
transaction, exposes the prior and proposed configurations, and invokes the
configured recovery callback. The callback must reconcile external side effects
and choose:

- **accept-new:** ensure the proposed revision and Committed Configuration are
  published, mark the Candidate clean, and remove the Pending Commit;
- **restore-prior:** ensure Committed Configuration matches the prior revision,
  reset the Candidate to that configuration, and remove the Pending Commit.

The library performs only state-directory transitions. It cannot infer or
automatically undo consumer-owned side effects.

If no recovery callback is configured or recovery fails, normal mutation remains
blocked and the result reports `JUSHELL_STATUS_RECOVERY_REQUIRED`.

### Finalize Failure

A finalize failure after publication leaves a Pending Commit and returns
`JUSHELL_STATUS_RECOVERY_REQUIRED`. The consumer may retry external cleanup and
resolve the transaction as accept-new or restore-prior.

## Result and Error Model

Every Shell Engine command and fallible component operation reports failures
through a `jushell_result`. Scalar and borrowed-handle accessors return their
values directly. Stable status values include:

- `JUSHELL_STATUS_OK`
- `JUSHELL_STATUS_NO_CHANGES`
- `JUSHELL_STATUS_INVALID_COMMAND`
- `JUSHELL_STATUS_INVALID_PATH`
- `JUSHELL_STATUS_INVALID_VALUE`
- `JUSHELL_STATUS_VALIDATION_FAILED`
- `JUSHELL_STATUS_IO_ERROR`
- `JUSHELL_STATUS_STATE_LOCKED`
- `JUSHELL_STATUS_STATE_CORRUPT`
- `JUSHELL_STATUS_UNSUPPORTED_STATE_VERSION`
- `JUSHELL_STATUS_APPLY_FAILED`
- `JUSHELL_STATUS_RECOVERY_REQUIRED`
- `JUSHELL_STATUS_REVISION_NOT_FOUND`
- `JUSHELL_STATUS_INTERNAL_ERROR`

Results may include:

- a human-readable message;
- a normalized configuration path;
- zero or more warnings;
- structured operation data accessible without `json-c`;
- a history collection;
- a Pending Commit summary;
- the initiated or completed revision ID.

The library returns errors through results rather than writing to global output
streams. Default rendering writes only through the configured host output
callback.

## Build and Packaging Plan

The later implementation uses CMake and CTest.

The default build produces a shared `libjushell` library with versioned ABI
metadata. An opt-in static `libjushell.a` target uses the same objects and public
headers.

The source tree contains one implementation translation unit,
`src/jushell_impl.c`, and no per-component source/header pairs. CMake treats the
component headers as public, single-file modules and includes
`jushell_impl.c` once in the library target.

Install output includes:

- `<jushell/jushell.h>`;
- `<jushell/result.h>`, `<jushell/schema.h>`, `<jushell/tree.h>`,
  `<jushell/state.h>`, `<jushell/revision.h>`, `<jushell/commit.h>`,
  `<jushell/render.h>`, and `<jushell/shell.h>`;
- shared library and optional static archive;
- pkg-config file `libjushell-c.pc`;
- CMake package files resolving `jushell-c`;
- imported target `jushell::jushell`;
- symbol visibility macros and compile definitions.

`json-c` is a private implementation dependency. It must not appear in the
declaration-only portion of an installed header, pkg-config `Requires` for
library consumers, or public ABI. Header-only consumers that enable persistence
implementation blocks must provide `json-c` themselves.

Consumers may use either:

- the installed `libjushell` shared or static library with declaration-only
  component headers; or
- one aggregate header-only implementation unit with
  `JUSHELL_IMPLEMENTATION`; or
- selected component implementations with their explicit per-section macros and
  dependency macros.

## Test Plan for the Future Implementation

### Schema and Tree

- Parse every node kind and scalar type.
- Reject unknown fields, malformed maps, invalid list item shapes, duplicate
  identities, and missing required leaves at commit.
- Preserve object schema order, sort map keys, and retain named-list order.
- Verify canonical JSON and SHA-256 checksums round-trip deterministically.
- Verify node and candidate validators restore the prior Candidate on failure.

### Shell Grammar

- Cover every core command in both modes.
- Cover quoting, escaping, zero-length arguments, Unicode strings, malformed
  quotes, and unsupported shell syntax.
- Verify container creation by `edit`, navigation with `up`/`top`, and exit
  behavior at each depth.
- Verify `show`, hierarchy rendering, `show | display set`, and subtree
  rendering snapshots.
- Verify custom command path matching, remaining arguments, safe mutation, and
  reserved core names.
- Verify batch execution stops at the first failure and preserves earlier
  accepted edits.

### Candidate and History

- Persist and resume a dirty Candidate across process restart.
- Verify `discard`, no-op commit, first commit, and repeated commits.
- Verify relative and absolute rollback, missing/pruned IDs, and parent IDs.
- Verify default and custom retention limits.
- Verify history ordering and host metadata round-trip.

### Durability and Recovery

- Inject failures during each commit step, including apply, pending writes,
  revision publication, current publication, candidate clearing, and finalize.
- Verify every ambiguous post-apply state requires recovery.
- Exercise accept-new and restore-prior recovery with consumer compensation.
- Verify lock contention returns immediately without waiting.
- Verify corrupt files, checksum mismatches, unsupported formats, and stale
  temporary files produce deterministic outcomes.

### Component Reuse

- Open a Commit Context directly from `jushell_commit_config` without creating a
  Shell Engine.
- Add and persist Candidate edits through commit-owned mutation APIs, then commit,
  inspect history, and roll back through the component API.
- Verify apply, finalize, and recovery callbacks receive the Commit Context and
  can use read-only component accessors.
- Exercise the State Store independently for lock contention and atomic
  read/write behavior.
- Verify a Commit Context owns its State Store and does not acquire a second
  writer lock through its Shell Engine wrapper.

### API and Packaging

- Compile every installed component header independently in declaration-only
  C99 mode.
- Assert declaration-only inclusion does not include `json-c`.
- Compile the aggregate `JUSHELL_IMPLEMENTATION` path.
- Compile selected per-section implementation macros with their documented
  dependency sets.
- Link declaration-only consumers without implementation macros.
- Use `<jushell/commit.h>` with a consumer-built command frontend and no
  `jushell_engine`.
- Verify direct commit callbacks receive `jushell_commit_context`.
- Verify the Shell Engine delegates to one Commit Context and State Store rather
  than opening a second writer lock.
- Exercise ABI-version and structure-size rejection.
- Link consumers through pkg-config and CMake package metadata.
- Build and test the shared library on Linux.
- Build the optional static archive and a representative consumer.
- Run a compile/smoke check on macOS where practical.

### Interactive Host Proof

Although implementation follows this document-only milestone, the eventual
first-executable proof must cover:

- host-provided lines and output;
- default prompts and renderer;
- a small typed schema with objects, maps, and one named list;
- custom validation and a custom command;
- simulated apply success and failure;
- exit, reopen, commit, history, and rollback.

## Deferred Decisions

- License and publication model.
- Exact lower-level component function signatures and additional convenience
  APIs; the module ownership and dependency rules in this specification are
  fixed.
- Per-component binary libraries or selective linking beyond API independence.
- Opaque consumer-defined commit payloads beyond the generic Configuration Tree.
- Broader POSIX or Windows portability guarantees.
- Concurrent read-only engines.
- General-purpose pipelines and richer Junos-like editing.
- `insert`, `move`, `load`, and `commit confirmed`.
- State-format migrations.
- Backend clients and asynchronous operation.
- Integration with the Linux software-router configurator.
