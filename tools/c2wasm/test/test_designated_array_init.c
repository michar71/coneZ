// EXPECTED:
// 26
#include <conez_api.h>
int g[5] = {[1]=2, [3]=4};
int gm[2][3] = {[1] = {[2] = 9}};

int setup() {
  int l[4] = {[0]=1, [2]=3};
  int lm[2][2] = {[1] = {[0] = 7}};
  print_i32(g[1] + g[3] + gm[1][2] + l[0] + l[2] + lm[1][0]);
  return g[1] + g[3] + gm[1][2] + l[0] + l[2] + lm[1][0];
}
void loop() {}
