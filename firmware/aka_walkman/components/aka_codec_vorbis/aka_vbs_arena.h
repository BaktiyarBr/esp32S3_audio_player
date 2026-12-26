// Memory for Tremor. It does not check what malloc returns, and a setup header
// can ask for any amount, so a failed allocation must not come back to it:
//
//   if (setjmp(arena->failed)) { aka_vbs_arena_leave(); return ESP_ERR_NO_MEM; }
//   aka_vbs_arena_enter(arena);
//   ... calls into Tremor ...
//   aka_vbs_arena_leave();
//
// aka_vbs_arena_release() gives back everything that was allocated, so that
// nothing of a half built state has to be taken apart.
#pragma once

#include <setjmp.h>
#include <stddef.h>

typedef union aka_vbs_block aka_vbs_block_t;

typedef struct {
    aka_vbs_block_t *first; // of the allocations in use
    size_t allocations;     // ever made, for the tests
    jmp_buf failed;
} aka_vbs_arena_t;

// Allocations of the calling task go to `arena` until the next leave.
void aka_vbs_arena_enter(aka_vbs_arena_t *arena);
void aka_vbs_arena_leave(void);

void aka_vbs_arena_release(aka_vbs_arena_t *arena);
