// Calls on a stack of their own. FAAD2 keeps tens of kilobytes of arrays on the
// stack in every call of a chain, far more than a caller's task has. The
// firmware version is aka_stack_rtos.c; the host tests have their own.
#pragma once

#include <stddef.h>

typedef struct aka_stack aka_stack_t;

// NULL without memory.
aka_stack_t *aka_stack_create(size_t bytes);

// Runs fn(arg) on the stack and returns when it has returned.
void aka_stack_run(aka_stack_t *stack, void (*fn)(void *arg), void *arg);

// NULL is allowed.
void aka_stack_destroy(aka_stack_t *stack);
