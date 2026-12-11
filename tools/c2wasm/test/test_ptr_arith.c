// EXPECTED:
// 0
#include <conez_api.h>
int setup() {
  int g;
  int *p;
  p = &g;
  p = p + 2;
  p = 1 + p;
  int d = p - p;
  print_i32(d);
  return d;
}
void loop() {}
