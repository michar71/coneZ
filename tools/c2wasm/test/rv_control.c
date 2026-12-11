/* Review R12, R34, R35, R49: case labels are constant expressions
 * (macros included), default may be anywhere, continue in a do-while
 * tests the condition, a switch may jump past a declaration. */
// EXPECTED:
// 10
// 20
// 30
// 40
// 50
// 60
// 70
// 80
// -1
// 111
// 110
// 100
// 10000
// 11000
// 1
// 2
// 3
// 101
// 5
// 6
// 0
// 1
// 2
// 3
// 0
// 8
// 1
// 5204
// 11
// 19
// 22
// 20
// 0
// 7
// 9
// 1
// 5
// 202
// 1120
#include <conez_api.h>
#define FIRST 1
#define SECOND (FIRST + 1)
#define MASK 0x10

int classify(int v) {
    switch (v) {
    case FIRST: return 10;
    case SECOND: return 20;
    case MASK | 1: return 30;
    case -3: return 40;
    case 'a': return 50;
    case (2 + 3) * 4: return 60;
    case 1 << 10: return 70;
    case 100 / 3: return 80;
    default: return -1;
    }
}
int fall(int v) {
    int r = 0;
    switch (v) {
    case 1: r += 1;
    case 2: r += 10;
    case 3: r += 100; break;
    default: r += 1000;
    case 4: r += 10000;
    }
    return r;
}
int mid_default(int v) {
    int r = 0;
    switch (v) {
    case 1: r = 1; break;
    default: r = 99;            /* falls into case 2 */
    case 2: r += 2; break;
    case 3: r = 3; break;
    }
    return r;
}
int first_default(int v) {
    switch (v) {
    default: return 0;
    case 5: return 5;
    case 6: return 6;
    }
}
int wide(long long v) {
    switch (v) {
    case 0x100000000LL: return 1;
    case 5: return 2;
    case -1: return 3;
    }
    return 0;
}
int loops(void) {
    int n = 0, i = 0;
    do {
        i++;
        if (i == 2) continue;   /* goes to the condition, not the top */
        n += i;
    } while (i < 4);
    return n;                   /* 1 + 3 + 4 */
}
int do_false(void) {
    int n = 0;
    do { n++; continue; } while (0);    /* runs once */
    return n;
}
int in_loop(void) {
    int total = 0;
    for (int i = 0; i < 6; i++) {
        switch (i) {
        case 0: continue;       /* continues the for loop */
        case 1: total += 1; break;
        case 2: { int j = 0; while (1) { j++; if (j == 3) break; } total += j; break; }
        default:
            if (i == 5) break;
            total += 100;
        }
        total += 1000;
    }
    return total;
}
int nested(int a, int b) {
    switch (a) {
    case 1:
        switch (b) { case 1: return 11; default: return 19; }
    case 2:
        switch (b) { default: break; case 2: return 22; }
        return 20;
    }
    return 0;
}
int past_decl(int v) {
    switch (v) {
    case 1:;
        int buf[3];
        buf[0] = 7;
        return buf[0];
    case 2:
        buf[1] = 8;             /* jumped past the declaration */
        buf[2] = buf[1] + 1;
        return buf[2];
    }
    return 0;
}
int empty_switch(int v) { switch (v) { } return 1; }
int only_default(int v) { switch (v) { default: return v + 1; } }
int twice_default(int v) {      /* two switches with a default, run again */
    int r = 0;
    for (int pass = 0; pass < 2; pass++) {
        switch (v) { case 1: r += 1; break; default: r += 10; }
        switch (v + pass) { default: r += 100; break; case 7: r += 1000; }
    }
    return r;
}

void setup(void) {
    print_i32(classify(1)); print_i32(classify(2)); print_i32(classify(17));
    print_i32(classify(-3)); print_i32(classify(97)); print_i32(classify(20));
    print_i32(classify(1024)); print_i32(classify(33)); print_i32(classify(3));
    print_i32(fall(1)); print_i32(fall(2)); print_i32(fall(3));
    print_i32(fall(4)); print_i32(fall(9));
    print_i32(mid_default(1)); print_i32(mid_default(2));
    print_i32(mid_default(3)); print_i32(mid_default(8));
    print_i32(first_default(5)); print_i32(first_default(6)); print_i32(first_default(7));
    print_i32(wide(0x100000000LL)); print_i32(wide(5)); print_i32(wide(-1));
    print_i32(wide(0x200000005LL));
    print_i32(loops());         /* 8 */
    print_i32(do_false());      /* 1 */
    print_i32(in_loop());       /* 5204 */
    print_i32(nested(1, 1)); print_i32(nested(1, 5));
    print_i32(nested(2, 2)); print_i32(nested(2, 3)); print_i32(nested(3, 3));
    print_i32(past_decl(1)); print_i32(past_decl(2));
    print_i32(empty_switch(4)); print_i32(only_default(4));
    print_i32(twice_default(1)); print_i32(twice_default(6));
}
