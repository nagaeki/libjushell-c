# Use a versioned C descriptor ABI

Consumer schemas will be declared as versioned C descriptor structures with
opaque engine and state handles, rather than JSON runtime schemas or public
`json-c` objects. Static C declarations give applications a natural extension
path while opaque objects and ABI/version sizing preserve room for compatible
growth.

## Considered Options

- Define command trees in runtime JSON with a callback-name registry.
- Expose mutable `json-c` data directly.
- Use versioned C descriptors and opaque handles.

## Consequences

Applications must implement command callbacks in C or provide a language
binding. Persistence and callback metadata may use JSON internally without
making `json-c` part of the installed ABI.
