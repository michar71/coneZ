/* Review R95: inline, register, volatile and restrict are accepted (and ignored);
 * the type words may come in any order. */
// EXPECTED:
// 36
// 242
// 26
#include <conez_api.h>
static inline int sq(int x) { return x * x; }
inline static int cube(const int x) { return x * x * x; }
volatile int vg = 3;
static volatile unsigned int svg = 4;
int sum(const int * restrict a, register int n) { int s = 0; for (register int i = 0; i < n; i++) s += a[i]; return s; }
long int li = 5;
unsigned long int uli = 6;
short int si = -7;
int unsigned iu = 8;
long long int lli = 9;
int long long ill = 10;
long unsigned lu = 11;
char unsigned cu = 200;
void setup(void) {
    int r = 2;
    volatile int v = sq(r);
    int * const cp = &r;
    const volatile int cv = 9;
    int arr[3] = {1, 2, 3};
    print_i32(v + cube(2) + vg + svg + sum(arr, 3) + *cp + cv);
    print_i32(li + uli + si + iu + (int)lli + (int)ill + lu + cu);
    print_i32(sizeof(long int) + sizeof(short int) + sizeof(long long int) + sizeof(unsigned long int) + sizeof(int long long));
}
