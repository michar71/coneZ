/* Review R42: an identifier longer than 63 characters is an error, not a
 * silently shortened name. */
#include <conez_api.h>
int a_very_long_name_a_very_long_name_a_very_long_name_a_very_long_name_x = 1;
void setup(void) { print_i32(a_very_long_name_a_very_long_name_a_very_long_name_a_very_long_name_x); }
// ERROR: 4: identifier too long (69 characters, the limit is 63): a_very_long_name_a_very_long_name_a_very_long_name_a_very_long_...
