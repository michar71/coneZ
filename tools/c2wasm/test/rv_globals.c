/* File-scope scalars of every type (held in wasm globals unless their
 * address is taken), consts, tentative definitions, pointers to globals. */
// EXPECTED:
// 5
// 0
// 1
// -5000000000
// 15
// 1.25
// 2.5
// 97
// 250
// 7
// 0.5
// 11
// 7
// -5000000001
// 2.5
// 0.625
// 98
// 4
// 1
// 0
// 1
// 4
// 3
// 1
// 1
// 2
// 3
// 7
// 8
// 8
// 4
// 3
// 18
// 43
// 254
// -128
// 3298534883328
// 1.5
// 6
// 3
// 6
// 21
// 7
#include <conez_api.h>
int gi = 5;
int gz;
unsigned int gu = 4000000000u;
long long gl = -5000000000LL;
unsigned long long gul = 18000000000000000000ULL;
float gf = 1.25f;
double gd = 2.5;
char gc = 'a';
unsigned char guc = 250;
const int K = 7;
const float KF = 0.5f;
int tent;
int tent = 11;
int taken = 3;
int *ptaken = &taken;
static int counter;
int *gptr;
int arr[4] = {K, K + 1, 3, 4};
int bump(void) { return ++counter; }
int post(void) { return counter++; }
void touch(void) { gi += 2; gl -= 1; gf *= 2; gd /= 4; gc++; guc += 10; gu >>= 1; gul /= 3; }
void setup(void) {
    print_i32(gi); print_i32(gz); print_i32(gu > 3000000000u); print_i64(gl); print_i32((int)(gul >> 60));
    print_f32(gf); print_f64(gd); print_i32(gc); print_i32(guc); print_i32(K); print_f32(KF); print_i32(tent);
    touch();
    print_i32(gi); print_i64(gl); print_f32(gf); print_f64(gd); print_i32(gc); print_i32(guc);
    print_i32(gu == 2000000000u); print_i32((int)(gul % 1000));
    gi++; ++gi; gi--; gi -= K;
    print_i32(gi);
    int a = gi++ + ++gi;
    print_i32(a); print_i32(gi);
    print_i32(bump()); print_i32(post()); print_i32(post()); print_i32(counter);
    *ptaken += 4; print_i32(taken); taken++; print_i32(*ptaken);
    gptr = arr; gptr++; print_i32(*gptr); gptr += 2; print_i32(*gptr); print_i32((int)(gptr - arr));
    gz = gi = 9; print_i32(gz + gi);
    gz = (gi = 3) + 1; print_i32(gz * 10 + gi);
    guc += 250; print_i32(guc);
    gc = 127; gc++; print_i32(gc);
    gl = gi; gl <<= 40; print_i64(gl);
    gf = gi; gd = gf / 2; print_f64(gd);
    gi = gi > 2 ? gi * 2 : 0; print_i32(gi);
    for (gz = 0; gz < 3; gz++) ; print_i32(gz);
    gi = 0; while (gi++ < 5) ; print_i32(gi);
    print_i32(sizeof(gi) + sizeof(gl) + sizeof(gc) + sizeof(gd));
    (void)gi; gi; gi++; print_i32(gi);
}
