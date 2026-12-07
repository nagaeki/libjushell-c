# Develop a separate generic shell library

`libjushell-c` will be developed as a standalone repository and package rather
than as a component of the Linux software-router configurator, because the shell
workflow is reusable by unrelated hierarchical configuration tools and a
separate lifecycle keeps backend concerns from shaping the reusable interface.

## Considered Options

- Keep the library in the configurator monorepo.
- Make the library specific to firewall configuration.
- Develop a separate library with consumer-defined schemas and callbacks.

## Consequences

The configurator will consume an external package when its integration is
designed. Until then, its existing spec and daemon-owned candidate/history model
remain unchanged.
