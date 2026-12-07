# jushell

This context describes the reusable hierarchical configuration library and the
shell workflow it supports for an embedding application.

## Interaction

**Consumer**:
An application that embeds the library and supplies its **Configuration
Schema**, **Shell Command Set**, callbacks, I/O, domain validation, and external
operations.
_Avoid_: host application, backend

**Shell Engine**:
A convenience façade that manages shell interaction, mode, working path, and
command dispatch around a **Commit Context**.
_Avoid_: shell environment, CLI

**Shell Frontend**:
The parsing and dispatch portion of a shell that handles command input and
modes without owning durable configuration state.
_Avoid_: CLI, operating-system shell

**Configuration Schema**:
A consumer declaration of the valid hierarchical configuration paths, node
forms, and leaf types.
_Avoid_: command schema, grammar, function tree, directory

**Shell Command Set**:
The fixed core commands and **Custom Commands** available to a **Shell
Frontend**.
_Avoid_: command schema

**Configuration Leaf**:
A terminal **Configuration Schema** node that accepts one typed configuration
value.
_Avoid_: entry

**Custom Command**:
A consumer-defined command that extends the fixed **Shell Command Set**.
_Avoid_: plugin command, callback command

**Operational Mode**:
The shell mode for read-only inspection and custom operational commands.
_Avoid_: execute mode

**Configuration Mode**:
The shell mode in which an operator edits a **Candidate** relative to a working
path.
_Avoid_: edit mode, configlet mode

**Working Path**:
The configuration path at which the next relative navigation or custom command
in **Configuration Mode** operates.
_Avoid_: cursor, current entry

## Configuration State

**Configuration Tree**:
The generic typed data that conforms to a consumer’s **Configuration Schema**.
_Avoid_: model, object model

**Candidate**:
The durable mutable **Configuration Tree** being edited before commit.
_Avoid_: draft, working configuration

**Committed Configuration**:
The configuration identified by the current **Revision**.
_Avoid_: running configuration, active configuration

**Revision**:
An immutable committed **Configuration Tree** together with its commit
metadata.
_Avoid_: version, snapshot

**Revision History**:
The retained, newest-first collection of **Revisions** available for inspection
and rollback.
_Avoid_: version history, change log

**Commit**:
The operation that validates a **Candidate**, invokes consumer side effects,
and publishes a new **Revision**.
_Avoid_: save, apply

**Rollback**:
An operation that loads a retained **Revision** into the **Candidate** without
changing **Committed Configuration**.
_Avoid_: revert, restore

**Discard**:
An operation that replaces the **Candidate** with **Committed Configuration**.
_Avoid_: reset, undo

**Apply Callback**:
A consumer operation that performs external side effects for a **Candidate**
being committed.
_Avoid_: backend commit, save hook

**Finalize Callback**:
An optional consumer notification that runs after a **Revision** is durably
published.
_Avoid_: post-commit hook

**Pending Commit**:
A durable record of a **Commit** whose external effects or durable publication
may not have completed consistently.
_Avoid_: transaction, failed commit

**Recovery Callback**:
A consumer operation that reconciles external effects for a **Pending Commit**
and chooses accept-new or restore-prior.
_Avoid_: retry hook, rollback hook

**Commit Context**:
A reusable object that owns a durable **Candidate**, **Committed
Configuration**, **Revision History**, and commit lifecycle without requiring a
**Shell Engine**.
_Avoid_: engine, repository

**State Store**:
A reusable storage primitive that owns the **State Directory** layout, writer
lock, atomic file operations, and temporary-file cleanup.
_Avoid_: database, state repository

**State Directory**:
The consumer-selected location in which the **Candidate**, **Committed
Configuration**, **Revisions**, and **Pending Commit** are stored.
_Avoid_: database, data store
