# Use modular header-only component APIs

The library will expose result, schema, tree, state, revision, commit,
rendering, and shell responsibilities as public single-header components under
`<jushell/...>`, with `<jushell/jushell.h>` as the umbrella include. Each
component contains its declarations and guarded implementation, a normal build
emits all implementations from one translation unit, and lower-level APIs can be
used by a different command frontend without creating a Shell Engine.

## Considered Options

- Use conventional `.c`/`.h` pairs for each section, with private headers between
  modules.
- Put the complete implementation in one amalgamated header with no reusable
  component boundaries.
- Use the existing engine-only API and require every consumer to start a shell.
- Build and version each component as a separate binary library.

## Consequences

Installed component headers are part of the stable ABI. Declaration-only
inclusion remains C99 and `json-c`-free, while guarded implementation blocks may
use private `json-c` and POSIX dependencies. Header-only consumers must enable
the explicit dependency closure for a selected component or use the aggregate
`JUSHELL_IMPLEMENTATION` macro.

The Shell Engine remains a convenience façade over a `jushell_commit_context`
and the other components. This keeps another CLI implementation outside this
project able to reuse commit versioning directly without introducing a second
versioning model or separate component artifacts.
