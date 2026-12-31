// A collection's programs (program.c): one title made of several, whose menu asks the console for another of them.
#pragma once
#include <switch/types.h>

void nx2_program_given(int index, const char *param_hex);  // what the menu started this program with
void nx2_program_path(const char *named);                  // the file it was started from, as it was named
void *nx2_program_override(const char *name);              // the SDK's functions answered here (NULL: not one of them)
int nx2_program_ask(u64 index);                            // the game asks for another: 1 when it is written down for the menu
void nx2_program_step(void);                               // on the log's own thread: writes it
