/* Review R77: a prototype and a definition that return different pointer types. */
#include <conez_api.h>
int *f(void);
char *f(void) { return "abc"; }
void setup(void) { print_i32(*f()); }
// ERROR: 4: function 'f' return type differs from its declaration
