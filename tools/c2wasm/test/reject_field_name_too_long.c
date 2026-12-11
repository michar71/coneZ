/* Review R57: a struct field name longer than 31 characters. */
#include <conez_api.h>
struct pt { int coordinate_value_along_horizontal_axis_a; };
void setup(void) { print_i32(1); }
