/* Saves, and the start and end of the app, for a game built both as an app of its own and as a NumPlay
 * module (NP_MODULE: its Makefile's `module` target).
 *
 * On its own, the game brings epsilon_app.h (Home held back, its RAM cleared on the way out) and
 * epsilon_files.h (ef_read, ef_write). Inside NumPlay the launcher does the first for all its games, and its
 * np_file_read and np_file_write (launcher/src/storage.c) are those same ef_read and ef_write: the module
 * calls them there and carries no copy of its own.
 *
 * Include in one file, in place of epsilon_app.h and epsilon_files.h. */
#ifndef NP_FILES_H
#define NP_FILES_H
#if NP_MODULE
#include <stdbool.h>
#include <stdint.h>
const uint8_t *np_file_read(const char *name, uint32_t *len);
bool np_file_write(const char *name, const void *data, uint32_t len);
#define ef_read np_file_read
#define ef_write np_file_write
#define np_app_begin() ((void)0)
#define np_app_end() 0
#else
#include "epsilon_app.h"
#include "epsilon_files.h"
#endif
#endif
