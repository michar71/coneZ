/* Review R77: a prototype and a definition whose pointer parameters differ. */
#include <conez_api.h>
int f(int *a);
int f(char *a) { return a[0]; }
void setup(void) { print_i32(1); }
// ERROR: 4: function 'f' parameter types differ from its declaration (a pointer to a different type)
