/* Review R3: a static local keeps its value between calls and is
 * initialised once. */
// EXPECTED:
// 101
// 102
// 103
// 3
// 52
// 54
// 3.5
// 6
// 2
// 1099511627778
// 3
// 100
#include <conez_api.h>
int next_id(void) { static int id = 100; id++; return id; }
int counter(void) { static int calls; calls = calls + 1; return calls; }
int other(void) { static int calls = 50; calls += 2; return calls; }
float accum(float x) { static float sum = 0.5f; sum += x; return sum; }
int *table(void) { static int t[4] = {1, 2, 3}; t[3]++; return t; }
long long wide(void) { static long long v = 1LL << 40; v++; return v; }
int deepest(int k) {
    static int seen;
    if (k > seen) seen = k;
    if (k > 0) deepest(k - 1);
    return seen;
}
char *label(void) { static char buf[4] = "ab"; buf[1]++; return buf; }

void setup(void) {
    print_i32(next_id());
    print_i32(next_id());
    print_i32(next_id());           /* 101 102 103 */
    counter(); counter();
    print_i32(counter());           /* 3 */
    print_i32(other());             /* 52 */
    print_i32(other());             /* 54 */
    accum(1.0f);
    print_f32(accum(2.0f));         /* 3.5 */
    table();
    int *t = table();
    print_i32(t[0] + t[1] + t[2]);  /* 6 */
    print_i32(t[3]);                /* 2 */
    wide();
    print_i64(wide());              /* 1099511627778 */
    deepest(3);
    print_i32(deepest(1));          /* 3 */
    label();
    print_i32(label()[1]);          /* 'd' = 100 */
}
