/* Review R106: a struct field can be an array of more than one dimension. */
// EXPECTED:
// 12
// 24
// 12
// 68
// 5
// 99
// 6
// 99
// 241
// 6
// 13
// 8
// 4
// 198
#include <conez_api.h>
#define N 2
struct M { int m[2][3]; char names[N][4]; uint16_t g[2][2][2]; int *pp[2][2]; int last; };
struct M gm = { {{1,2,3},{4,5,6}}, {"ab", "cd"}, {{{1,2},{3,4}},{{5,6},{7,8}}}, {{0,0},{0,0}}, 99 };
void setup(void) {
    struct M s;
    for (int i = 0; i < 2; i++) for (int j = 0; j < 3; j++) s.m[i][j] = i * 10 + j;
    print_i32(s.m[1][2]); print_i32(sizeof(s.m)); print_i32(sizeof(s.m[0])); print_i32(sizeof(struct M));
    print_i32(gm.m[1][1]); print_i32(gm.names[1][0]); print_i32(gm.g[1][0][1]); print_i32(gm.last);
    s.names[0][0] = 'x'; s.names[1][3] = 'y'; print_i32(s.names[0][0] + s.names[1][3]);
    int v = 5; s.pp[1][0] = &v; *s.pp[1][0] = 6; print_i32(v);
    struct M *p = &gm; p->m[0][2] += 10; print_i32(p->m[0][2]); print_i32(p->g[1][1][1]);
    int *row = gm.m[1]; print_i32(row[0]);
    print_i32(gm.names[0][1] + gm.names[1][1]);
}
