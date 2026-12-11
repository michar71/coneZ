/* Review R1, R8, R9, R13: a macro that names itself, comments on
 * directive lines, replacement text longer than 127 characters. */
// EXPECTED:
// 6
// 7
// 20
// 11
// 11
// 2
// 14000105
#include <conez_api.h>

int STEP = 5;
#define STEP (STEP + 1)          /* the inner STEP is not expanded again */
#define PING PONG
#define PONG PING
#define LIMIT 10 // a line comment is not part of the value
#define SCALE 3 /* nor is a block comment */ + 4
#define SPLIT 5 /* a comment that
                   runs over two lines */ + 6
#ifdef LIMIT /* comment after the name */
#define HAVE_LIMIT 1
#endif
#ifndef NOPE // comment after the name
#define HAVE_NOPE 0
#endif
#if LIMIT > 5 // comment after the expression
#define BIG_LIMIT 1
#else /* not taken */
#define BIG_LIMIT 0
#endif /* LIMIT */
#define LONG_SUM (1000001 + 1000002 + 1000003 + 1000004 + 1000005 + 1000006 + 1000007 + 1000008 + 1000009 + 1000010 + 1000011 + 1000012 + 1000013 + 1000014)
/* (a function-like macro is an error: see reject_funclike_macro.c) */
#undef LIMIT // comment
#define LIMIT 20

int PING = 7;

void setup(void) {
    int x = STEP;
    print_i32(x);               /* 6 */
    print_i32(PING);            /* 7 */
    print_i32(LIMIT);           /* 20 */
    print_i32(SCALE * 2);       /* 3 + 4 * 2 = 11 */
    print_i32(SPLIT);           /* 11 */
    print_i32(HAVE_LIMIT + HAVE_NOPE + BIG_LIMIT);  /* 2 */
    print_i32(LONG_SUM);        /* 14000105 */
}
