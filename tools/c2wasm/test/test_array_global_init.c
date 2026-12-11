// EXPECTED:
// 6
#include <conez_api.h>
int arr[3] = {1, 2, 3};
int setup() { print_i32(arr[0] + arr[1] + arr[2]);
 return arr[0] + arr[1] + arr[2]; }
void loop() {}
