// The browse port on the host: the card is a fresh folder under TMPDIR.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Makes an empty card. The path of a file on it is test_path().
void test_card_new(void);
void test_card_remove(void);
void test_card_present(bool present);
// "<card>/<name>"; the result is good for the next three calls.
const char *test_path(const char *name);
// Creates the file and the folders in front of it.
void test_file(const char *name, const char *content);
// The content of a file of the card, or "" if there is none.
const char *test_content(const char *name);
