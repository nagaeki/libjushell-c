# libjushell-c

`libjushell-c` is a reusable C99 library for applications that expose
hierarchical configuration through a command shell. Consumers describe their
configuration with a typed schema; the library provides a generic
configuration tree and, as the project develops, the durable editing,
revision, commit, and recovery workflow around it.

## Project status

This is an early-stage implementation targeting `0.1.0` as its first release,
following Semantic Versioning. The result, schema, tree, state, revision,
commit, render, and shell components are available under `<jushell/...>`. The
Revision component owns persisted Revision envelopes and bounded History. The
Commit Context owns the durable editable Candidate and publishes successful
Commits as immutable Revisions and Committed Configuration, with rollback and
discard. Pending Commits journal each publication phase and block mutation
until the consumer's Recovery Callback accepts the proposed state or restores
the prior state. The Shell Engine adds host-driven parsing, modes, navigation,
durable editing, commit, history, rollback, discard, recovery, and reopen
workflows around one Commit Context. The default renderer produces hierarchy
blocks, copyable set lines, Revision History, and structured diagnostics as
caller-owned strings.

## Current capabilities

- Versioned C descriptor schemas for objects, maps, named ordered lists, and
  leaves.
- String, signed and unsigned integer, double, boolean, and enum leaf types.
- Schema validation, including node shape, required list identities, and enum
  values.
- Consumer callbacks for validating leaf changes and map keys.
- Opaque paths, typed values, and configuration trees.
- Transactional in-memory edits: failed mutations leave the tree unchanged.
- Structured results with status codes, messages, paths, and warnings.
- State Store initialization with a private directory and exclusive writer lock.
- Atomic state-document replacement with file and directory synchronization.
- Symlink rejection and safe cleanup of interrupted temporary documents.
- Direct Commit Context use without a Shell Engine.
- Durable Candidate mutations for typed values, container creation, and
  deletion, with persistence across close and reopen.
- Required-field and consumer validation before Commit side effects.
- Optional Apply and Finalize callbacks with immutable Candidate and Committed
  Configuration snapshots.
- Monotonic Revision publication with parent metadata and canonical
  configuration checksums.
- Durable `prepared`, `applied`, and `published` Pending Commit phases with
  crash-safe reopening in recovery-required mode.
- Reopening of Pending Commit documents using the earlier v1 envelope.
- Ambiguous Apply Callback outcomes preserve the Pending Commit for recovery
  while definite pre-effect failures retain the dirty Candidate for retry.
- Pending Commit inspection through prior/proposed Revision and configuration
  accessors, plus consumer-directed accept-new and restore-prior recovery.
- Recovery guards across mutation, commit, rollback, discard, and
  container-creating edits; missing or failing Recovery Callbacks preserve the
  block and return `JUSHELL_STATUS_RECOVERY_REQUIRED`.
- Newest-first Revision History with host metadata, current-Revision marking,
  bounded retention, and cleanup warnings that do not reverse successful
  Commits.
- Relative and absolute rollback into a persisted dirty Candidate, plus discard
  that restores and persists a clean Candidate across reopen.
- Commit-owned writer-lock ownership and read-only Candidate and Committed
  Configuration handles.
- Default hierarchy and copyable set-line rendering with canonical ordering,
  subtree identity, JSON-style string escaping, and input-grammar-safe paths.
- Newest-first Revision History rendering with current-Revision marking and
  compact host metadata summaries.
- Structured result, path, and warning rendering without process-global streams.
- Host-I/O-driven Operational and Configuration modes with configurable prompts.
- V1 tokenization for quoting, escaping, adjacency, Unicode bytes, blank lines,
  and unsupported pipelines.
- `configure`, `edit`, `up`, `top`, `show`, `exit`, `set`, `delete`, `commit`,
  `rollback`, and `discard` dispatch with Core Command precedence.
- Container-creating navigation and typed Candidate edits persisted through one
  engine-owned Commit Context.
- Single-line, stopping batch, and interactive execution without process-global
  standard streams or terminal mode changes.
- Custom Operational and Configuration commands plus tree, history, and result
  renderer overrides.

Rendering results are caller-owned strings released with
`jushell_render_string_destroy()`.

The public umbrella header is `<jushell/jushell.h>`. Its current component
headers are:

| Header | Responsibility |
| --- | --- |
| `<jushell/result.h>` | Statuses, messages, paths, and warnings |
| `<jushell/schema.h>` | Schema descriptors and validation |
| `<jushell/tree.h>` | Paths, values, configuration trees, and canonical JSON |
| `<jushell/state.h>` | State Directory, writer lock, atomic documents, and Revision files |
| `<jushell/revision.h>` | Revision envelopes, History, retention, checksums, and lookup |
| `<jushell/commit.h>` | Durable Candidate lifecycle, publication, rollback, discard, and safe mutations |
| `<jushell/render.h>` | Default Configuration Tree, History, and diagnostic rendering |
| `<jushell/shell.h>` | Shell Engine, tokenization, modes, host I/O, and command dispatch |

See [`tests/test_schema_tree.c`](tests/test_schema_tree.c) for a representative
object, map, list, enum, and validator schema, and
[`tests/test_state.c`](tests/test_state.c) for State Store lifecycle and atomic
document behavior.

## Requirements

- A C99 compiler
- CMake 3.16 or newer
- `json-c` to build the library or a header-only implementation
- `pkg-config` only when consuming the installed module through pkg-config

Installed declaration-only headers do not require `json-c`, expose `json-c`
types, or add it to the public link requirements of the shared library.

## Build and test

```sh
cmake -S . -B build
cmake --build build
cd build && ctest --output-on-failure
```

The build directory is ignored by Git. Use a separate directory such as
`build-asan` or `build-strict` when testing another configuration.

The default build produces `libjushell` as a shared library with ABI major
version 1. To build the optional static archive from the same implementation
translation unit:

```sh
cmake -S . -B build-static -DJUSHELL_BUILD_STATIC=ON
cmake --build build-static
```

## Install

Choose an installation prefix when configuring if the package should be
relocatable from that prefix:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/desired/prefix
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build
```

The install tree contains all nine public headers, the versioned shared
library, the CMake package, and `libjushell-c.pc`. Add
`-DJUSHELL_BUILD_STATIC=ON` while configuring to include `libjushell.a` and the
`jushell::jushell_static` CMake target.

## Use in a CMake project

After installing, resolve the package and link the imported target:

```cmake
find_package(jushell-c 0.1.0 CONFIG REQUIRED)
target_link_libraries(your_app PRIVATE jushell::jushell)
```

Static consumers use `jushell::jushell_static`. Its private `json-c` link
dependency is supplied by the installed CMake package, while code using the
installed declarations still does not include a `json-c` header.

The repository can also be added directly to another CMake project:

```cmake
add_subdirectory(path/to/libjushell-c)
target_link_libraries(your_app PRIVATE jushell::jushell)
```

Then include the public API:

```c
#include <jushell/jushell.h>
```

## Use through pkg-config

The installed `libjushell-c` module points to the shared library by default:

```sh
cc -std=c99 app.c $(pkg-config --cflags --libs libjushell-c)
```

For a static link, include private dependency flags with
`pkg-config --cflags --libs --static libjushell-c`. The ordinary module output
does not require consumers to discover or link `json-c`.

## Header implementation modes

The installed headers support the same implementation choices as the source
tree. Define each implementation macro in exactly one translation unit. The
aggregate mode is:

```c
#define JUSHELL_IMPLEMENTATION
#include <jushell/jushell.h>
```

This requires the private `json-c` headers and library. The complete macro set
for the normal build is `JUSHELL_RESULT_IMPLEMENTATION`,
`JUSHELL_SCHEMA_IMPLEMENTATION`, `JUSHELL_TREE_IMPLEMENTATION`,
`JUSHELL_STATE_IMPLEMENTATION`, `JUSHELL_REVISION_IMPLEMENTATION`,
`JUSHELL_COMMIT_IMPLEMENTATION`, `JUSHELL_RENDER_IMPLEMENTATION`, and
`JUSHELL_SHELL_IMPLEMENTATION`.

Selected component implementations must enable their declared dependency
closure. For example, a tree-only program defines the result, schema, and tree
implementation macros before including `<jushell/tree.h>`:

```c
#define JUSHELL_RESULT_IMPLEMENTATION
#define JUSHELL_SCHEMA_IMPLEMENTATION
#define JUSHELL_TREE_IMPLEMENTATION
#include <jushell/tree.h>
```

The component dependency graph and required implementation closures are listed
in [`SPEC.md`](SPEC.md). Components that persist or serialize configuration
need `json-c` when implemented in the consumer translation unit.

The normal library build defines the implementations in
[`src/jushell_impl.c`](src/jushell_impl.c). Header-only use is also supported by
using the modes above without linking `libjushell`.

## Repository guide

- [`SPEC.md`](SPEC.md) defines the intended architecture and public contract.
- [`GLOSSARY.md`](GLOSSARY.md) defines project terminology.
- [`docs/adr/`](docs/adr/) records architectural decisions.
- [`AGENTS.md`](AGENTS.md) contains repository guidance for coding agents.
- [`include/jushell/`](include/jushell/) contains the public API.
- [`tests/`](tests/) contains the CTest test programs.

Use the repository's GitHub issue tracker for bugs, feature proposals, and
implementation specifications.
