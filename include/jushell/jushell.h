#ifndef JUSHELL_JUSHELL_H
#define JUSHELL_JUSHELL_H

#if defined(JUSHELL_IMPLEMENTATION) && defined(__APPLE__) && \
    !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#if defined(JUSHELL_IMPLEMENTATION) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include <jushell/result.h>
#include <jushell/schema.h>
#include <jushell/tree.h>
#include <jushell/state.h>
#include <jushell/revision.h>
#include <jushell/commit.h>
#include <jushell/render.h>
#include <jushell/shell.h>

#endif
