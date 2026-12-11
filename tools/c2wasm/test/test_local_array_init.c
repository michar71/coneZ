// EXPECTED:
// 6
#include <conez_api.h>
int setup() {
  int a[3] = {1, 2, 3};
  print_i32(a[0] + a[1] + a[2]);
  return a[0] + a[1] + a[2];
}
void loop() {}
