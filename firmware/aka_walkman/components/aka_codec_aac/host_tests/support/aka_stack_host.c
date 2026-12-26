// Host stand-in for aka_stack_rtos.c: the host's own stack is deep enough.
#include <stdlib.h>

#include "aka_stack.h"

struct aka_stack {
    int unused;
};

aka_stack_t *aka_stack_create(size_t bytes)
{
    (void)bytes;
    return malloc(sizeof(struct aka_stack));
}

void aka_stack_run(aka_stack_t *stack, void (*fn)(void *arg), void *arg)
{
    (void)stack;
    fn(arg);
}

void aka_stack_destroy(aka_stack_t *stack)
{
    free(stack);
}
