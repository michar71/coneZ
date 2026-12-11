/* Review R57: a struct field name longer than 31 characters. */
#include <conez_api.h>
struct pt { int coordinate_value_along_horizontal_axis_a; };
void setup(void) { print_i32(1); }
// ERROR: 3: struct field name too long (40 characters, the limit is 31): coordinate_value_along_horizontal_axis_a
