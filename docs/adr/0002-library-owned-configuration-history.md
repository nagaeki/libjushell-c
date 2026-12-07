# Let the library own candidate and revision state

The library will own the durable Candidate, Committed Configuration, revisions,
and recovery transaction while consumers apply external state through
callbacks. Backend duplication of candidate and history logic would create
conflicting sources of truth and make reusable CLI construction unnecessarily
complex.

## Considered Options

- Keep candidate and history in each consumer backend.
- Let the shell own all configuration state and use the backend only for
  application.
- Synchronize library and backend stores.

## Consequences

Consumers must make their apply operations idempotent enough to support
recovery. Integrating the Linux software-router configurator requires a later
decision that replaces its current daemon-owned candidate/history responsibilities.
