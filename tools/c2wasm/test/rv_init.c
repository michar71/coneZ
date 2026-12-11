/* Review R22, R50, R52, R53: initialiser lists for arrays of structs and
 * nested aggregates, the rest of a partly initialised local is zero,
 * `T *a, b;` makes only a a pointer (in structs and at file scope). */
// EXPECTED:
// 20
// 131
// 2
// 4
// 1
// 13
// 9
// 7
// 78
// 114
// 30
// 8
// 1.5
// 100
// 3
// 2.5
// 0
// 67
// 10
// 6
// 111
// 0
// -0.5
// 1099511627775
// 16
// 114
// 3
// 6
// 128
// 0.5
// 4321
// 104
// 5
// 122
// 12
// 1.5
// 9
// 5
// 20
#include <conez_api.h>
struct Pt { int x; int y; };
struct Rec { char tag; int vals[3]; struct Pt at; float w; };
struct Node { int v; struct Node *next; };
struct Mix { int *a, b, c; char *s, t; };       /* a and s are the pointers */
struct Node *head, *tail;
struct Node n1, n2;
int *gp1, gplain, *gp2;
struct Pt gpts[3] = {{1, 2}, {3, 4}};
struct Pt flat[2] = {5, 6, 7, 8};
struct Rec grec = {'r', {10, 20, 30}, {7, 8}, 1.5f};
struct Rec gdes = {.vals = {1, 2}, .w = 2.5f, .tag = 'd'};
int gsparse[6] = {[4] = 44, [1] = 11, 12};
int gmat[2][3] = {{1}, {4, 5}};
char gname[8] = "abc";
char gauto[] = "hello";
float gfl[3] = {1, 2.5, -3};
long long gll[2] = {1LL << 40, -1};
int *gptrs[2] = {&gsparse[1], gmat[1]};
char *gstrs[2] = {"one", "three"};
int *gaddr = &gplain;

int scratch(int n) {
    int junk[12];
    for (int i = 0; i < 12; i++) junk[i] = 0x55555555 + n;
    return junk[n & 7];
}
int partial(void) {
    int a[8] = {1, 2};
    int s = 0;
    for (int i = 0; i < 8; i++) s += a[i];
    return s;
}

void setup(void) {
    print_i32(sizeof(struct Mix));  /* 20 */
    struct Mix m;
    m.b = 5; m.c = 6; m.t = 'x';
    print_i32(m.b + m.c + m.t);     /* 131 */
    head = &n1; tail = &n2;
    n1.v = 1; n2.v = 2;
    head->next = tail; tail->next = 0;
    print_i32(head->next->v);       /* 2 */
    print_i32(sizeof(tail));        /* 4 */
    print_i32(head != tail);        /* 1 */
    gplain = 9; gp1 = &gplain; gp2 = gp1;
    print_i32(*gp2 + sizeof(gplain));   /* 13 */
    print_i32(*gaddr);              /* 9 */
    print_i32(gpts[1].x + gpts[1].y + gpts[2].x);   /* 7 */
    print_i32(flat[1].x * 10 + flat[1].y);          /* 78 */
    print_i32(grec.tag);
    print_i32(grec.vals[2]);
    print_i32(grec.at.y);
    print_f32(grec.w);              /* 114 30 8 1.5 */
    print_i32(gdes.tag);
    print_i32(gdes.vals[0] + gdes.vals[1] + gdes.vals[2]);
    print_f32(gdes.w);
    print_i32(gdes.at.x);           /* 100 3 2.5 0 */
    print_i32(gsparse[1] + gsparse[2] + gsparse[4] + gsparse[0]);   /* 67 */
    print_i32(gmat[0][0] + gmat[0][1] + gmat[1][0] + gmat[1][1] + gmat[1][2]);  /* 10 */
    print_i32(sizeof(gauto));
    print_i32(gauto[4]);
    print_i32(gname[3]);            /* 6 111 0 */
    print_f32(gfl[1] + gfl[2]);     /* -0.5 */
    print_i64(gll[0] + gll[1]);     /* 1099511627775 */
    print_i32(*gptrs[0] + gptrs[1][1]);     /* 16 */
    print_i32(gstrs[1][2]);         /* 114 */

    scratch(3);                     /* leave non-zero bytes behind */
    print_i32(partial());           /* 3 */
    scratch(5);
    struct Pt lp[3] = {{1, 2}, {3}};
    print_i32(lp[0].x + lp[0].y + lp[1].x + lp[1].y + lp[2].x + lp[2].y);   /* 6 */
    struct Rec lr = {'q', {4, 5}, {6}, 0.5f};
    print_i32(lr.tag + lr.vals[0] + lr.vals[1] + lr.vals[2] + lr.at.x + lr.at.y);   /* 128 */
    print_f32(lr.w);                /* 0.5 */
    int lm[2][2] = {{1, 2}, {3, 4}};
    print_i32(lm[0][0] + lm[0][1] * 10 + lm[1][0] * 100 + lm[1][1] * 1000); /* 4321 */
    char lname[8] = "hi";
    print_i32(lname[0] + lname[2] + lname[7]);  /* 104 */
    char lauto[] = "wxyz";
    print_i32(sizeof(lauto));       /* 5 */
    print_i32(lauto[3]);            /* 122 */
    int v = 3;
    int ldyn[3] = {v, v * 2, v + scratch(0) * 0};
    print_i32(ldyn[0] + ldyn[1] + ldyn[2]);     /* 12 */
    double ld[2] = {1.5};
    print_f64(ld[0] + ld[1]);       /* 1.5 */
    struct Pt des = {.y = 9};
    print_i32(des.x + des.y);       /* 9 */
    int ldes[4] = {[2] = 5};
    print_i32(ldes[0] + ldes[2] + ldes[3]);     /* 5 */
    struct Pt one = {4, 5};
    print_i32(one.x * one.y);       /* 20 */
}
