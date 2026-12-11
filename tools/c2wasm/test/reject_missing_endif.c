/* Review R71: an #if that is never closed. */
#include <conez_api.h>
void setup(void) { print_i32(1); }
#if 0
void old_code(void) { }
void loop(void) { print_i32(2); }
// ERROR: 8: missing #endif: the #if / #ifdef at line 4 is still open at the end of the file
