/* Review R73: int8_t, uint8_t, short, int16_t and uint16_t are 1 and 2 bytes wide:
 * in sizeof, in arrays and structs, and in the way a value wraps. */
// EXPECTED:
// 1
// 1
// 2
// 2
// 2
// 2
// 2
// 20
// 8
// 4
// 4
// 44
// -56
// 4464
// -25536
// -5
// 65535
// 1
// 2
// 3
// 4464
// -1
// -32768
// -25536
// 255
// 0
// 1
// 1
// 1
// -2
// 65535
// -4
// -5
// 6
// 10
// -11
// 12
// 4
// 4
// -32768
// -128
// 65535
// 255
// -5536
// 14464
// 1
// -32768
// 0
// -56
// 4464
// 0
// 0
// 1
// 1234
// 1
// 1234
// 2
// 1
// 210
// 4
// -25536
// 4464
// 1
// -127
// -1
// 255
// -25535
// 4463
// 44
// -56
// 4464
// -25536
// -4464
// 65535
// 3
// 22136
// 17767
// 120
// 65536
// 4
// 4
// -65535
// -65536
// 1
// -1
// 32767
// 65534
// 65535
// -1
// 3
// -3
// 0
// 2
// 5
// 10
// 32768
// 32767
// -32768
// -31072
// 34464
// 31071
// 1
// 1
// 1
// 65535
// 65534
// 65534
// 65535
#include <conez_api.h>
struct S { uint8_t a; int16_t b; uint16_t c; int8_t d; short e; unsigned short f; uint8_t h[3]; int16_t i[2]; };
uint8_t g8 = 300;
int8_t gs8 = 200;
uint16_t g16 = 70000;
int16_t gs16 = 40000;
short gsh = -5;
unsigned short gush = 65535;
uint16_t garr[4] = {1, 65536 + 2, 3, 70000};
int16_t gsarr[3] = {-1, 32768, 40000};
uint8_t gb[4] = {255, 256, 257, 1};
struct S gstruct = {1, -2, 65535, -4, -5, 6, {8, 9, 10}, {-11, 12}};
uint16_t add16(uint16_t a, uint16_t b) { return a + b; }
int16_t neg16(int16_t a) { return -a; }
uint8_t inc8(uint8_t a) { return a + 1; }
int8_t s8(int v) { return v; }
short sh(int v) { return v; }
void setup(void) {
    print_i32(sizeof(uint8_t)); print_i32(sizeof(int8_t)); print_i32(sizeof(uint16_t)); print_i32(sizeof(int16_t));
    print_i32(sizeof(short)); print_i32(sizeof(unsigned short)); print_i32(sizeof(short int)); print_i32(sizeof(struct S));
    print_i32(sizeof(garr)); print_i32(sizeof(gb)); print_i32(sizeof(gstruct.i));
    print_i32(g8); print_i32(gs8); print_i32(g16); print_i32(gs16); print_i32(gsh); print_i32(gush);
    for (int i = 0; i < 4; i++) print_i32(garr[i]);
    for (int i = 0; i < 3; i++) print_i32(gsarr[i]);
    for (int i = 0; i < 4; i++) print_i32(gb[i]);
    print_i32(gstruct.a); print_i32(gstruct.b); print_i32(gstruct.c); print_i32(gstruct.d);
    print_i32(gstruct.e); print_i32(gstruct.f); print_i32(gstruct.h[2]); print_i32(gstruct.i[0]); print_i32(gstruct.i[1]);
    uint8_t a = 250; a += 10; print_i32(a);
    uint16_t b = 65530; b += 10; print_i32(b);
    int16_t c = 32767; c++; print_i32(c);
    int8_t d = 127; d++; print_i32(d);
    uint16_t e = 0; e--; print_i32(e);
    uint8_t f = 0; f--; print_i32(f);
    short s = 30000; s = s * 2; print_i32(s);
    unsigned short us = 40000; us = us + us; print_i32(us);
    print_i32(add16(65535, 2)); print_i32(neg16(-32768)); print_i32(inc8(255)); print_i32(s8(200)); print_i32(sh(70000));
    uint16_t arr[3]; arr[0] = 65535; arr[1] = 65536; arr[2] = -1; arr[0]++; arr[2] += 2;
    print_i32(arr[0]); print_i32(arr[1]); print_i32(arr[2]);
    uint16_t *p = arr; p++; *p = 1234; print_i32(arr[1]); print_i32((int)(p - arr)); print_i32(*p++); print_i32((int)(p - arr));
    int16_t *q = (int16_t *)arr; print_i32(q[2]);
    uint8_t *bp = (uint8_t *)arr; print_i32(bp[2]); print_i32(bp[3]);
    struct S st; st.b = 40000; st.c = 70000; st.a = 257; st.d = 129; st.i[1] = 65535; st.h[1] = 511;
    print_i32(st.b); print_i32(st.c); print_i32(st.a); print_i32(st.d); print_i32(st.i[1]); print_i32(st.h[1]);
    st.b++; st.c += 65535; print_i32(st.b); print_i32(st.c);
    print_i32((uint8_t)300); print_i32((int8_t)200); print_i32((uint16_t)70000); print_i32((int16_t)40000); print_i32((short)-70000);
    print_i32((uint16_t)-1); print_i32((int16_t)3.9f);
    int big = 0x12345678; print_i32((uint16_t)big); print_i32((int16_t)(big >> 4)); print_i32((uint8_t)big);
    uint16_t x1 = 65535, x2 = 1; print_i32(x1 + x2); print_i32(sizeof(x1 + x2)); print_i32(sizeof(-x1)); print_i32(-x1); print_i32(~x1);
    int16_t n1 = -1; uint16_t n2 = 1; print_i32(n1 < n2); print_i32(n1 >> 1); print_i32(x1 >> 1);
    long long ll = x1; ll += n1; print_i64(ll);
    float fl = x1; print_i32((int)fl); double db = n1; print_i32((int)db);
    uint16_t t1 = 3.99; print_i32(t1); int16_t t2 = -3.99; print_i32(t2);
    static uint16_t sl = 65535; sl++; print_i32(sl);
    static int16_t sa[2] = {-7, 9}; print_i32(sa[0] + sa[1]);
    const uint16_t K = 65536 + 5; print_i32(K);
    uint16_t loopv; int cnt = 0; for (loopv = 65530; loopv != 4; loopv++) cnt++; print_i32(cnt);
    x1 = 10; x1 <<= 14; print_i32(x1); x1 = 65535; x1 /= 2; print_i32(x1); n1 = -32768; n1 /= -1; print_i32(n1);
    n1 = 100; n1 *= 1000; print_i32(n1); x1 = 100; x1 *= 1000; print_i32(x1); x1 ^= 0xFFFFFF; print_i32(x1);
    print_i32(x1 ? 1 : 0); x1 = 0; print_i32(!x1); print_i32(x1-- == 0); print_i32(x1); print_i32(--x1); print_i32(x1++); print_i32(x1);
}
