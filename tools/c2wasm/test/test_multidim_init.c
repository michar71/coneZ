// EXPECTED:
// 25
#include <conez_api.h>
int g[2][3] = {{1,2,3},{4,5,6}};
int setup() {
  int m[2][2] = {{7,8},{9,10}};
  print_i32(g[1][2] + g[0][1] + m[1][0] + m[0][1]);
  return g[1][2] + g[0][1] + m[1][0] + m[0][1];
}
void loop() {}
