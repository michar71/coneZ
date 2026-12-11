/* Review R95: typedef is not supported, and says so. */
#include <conez_api.h>
typedef struct { int x; int y; } Point;
void setup(void) { print_i32(1); }
// ERROR: 3: 'typedef' is not supported
