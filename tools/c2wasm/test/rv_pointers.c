/* Review R16-R19, R23, R28, R32, R33: pointers keep their own type as
 * globals, return values, array elements and through casts and several
 * levels; a dereference that gives a struct or an array gives its address. */
// EXPECTED:
// 101
// 3.5
// 1
// 111
// 2.5
// 1.5
// 77
// 108
// 12
// 101
// 101
// 4
// 1
// 108
// 2.5
// 6
// 44
// 22
// 3
// 1
// 6
// 5
// 3
// 4
// 1
// 7
// 6
// 6
// 6
#include <conez_api.h>
struct P { int x; int y; };
char text[8] = "hello";
double dvals[3] = {1.5, 2.5, 3.5};
char *gcp;
double *gdp;
char *names[3];             /* three pointers: 12 bytes */
int after_names = 77;
struct P pts[2];
int grid[2][3] = {{1, 2, 3}, {4, 5, 6}};

char *get_text(void) { return text; }
double *get_dvals(void) { return dvals; }
struct P *get_pt(int i) { return &pts[i]; }
void set_out(char **out) { *out = text + 1; }
void set_dout(double **out, double *v) { *out = v; }

void setup(void) {
    gcp = text;
    gdp = dvals;
    print_i32(gcp[1]);              /* 101 */
    print_f64(gdp[2]);              /* 3.5 */
    print_i32(gcp == text);         /* 1 */
    print_i32(*(get_text() + 4));   /* 111 */
    print_f64(get_dvals()[1]);      /* 2.5 */
    print_f64(*get_dvals());        /* 1.5 */
    names[0] = text; names[1] = text + 1; names[2] = text + 2;
    print_i32(after_names);         /* 77 */
    print_i32(names[2][0]);         /* 108 */
    print_i32(sizeof(names));       /* 12 */
    char *s = 0;
    set_out(&s);
    print_i32(*s);                  /* 101 */
    char **pp = &s;
    print_i32(**pp);                /* 101 */
    print_i32(sizeof(*pp));         /* 4 */
    print_i32(sizeof(**pp));        /* 1 */
    print_i32((*pp)[1]);            /* 108 */
    double *dp = 0;
    set_dout(&dp, dvals + 1);
    print_f64(*dp);                 /* 2.5 */
    double **dpp = &dp;
    print_f64(**dpp + (*dpp)[1]);   /* 6 */
    pts[0].x = 11; pts[0].y = 22; pts[1].x = 33; pts[1].y = 44;
    struct P *p = get_pt(1);
    print_i32((*p).y);              /* 44 */
    print_i32(get_pt(0)->y);        /* 22 */
    print_i32((*grid)[2]);          /* 3 */
    print_i32(**grid);              /* 1 */
    print_i32(*(*(grid + 1) + 2));  /* 6 */
    int raw[2];
    raw[0] = 0x01020304; raw[1] = 0;
    unsigned char *bytes = (unsigned char *)raw;    /* a cast changes the pointee */
    print_i32(bytes[0] + bytes[3]);                 /* 5 */
    print_i32(*((unsigned char *)raw + 1));         /* 3 */
    print_i32(*(char *)raw);                        /* 4 */
    float f = 1.0f;
    print_i32(*(int *)&f == 0x3F800000);            /* 1 */
    int vals[3];
    vals[0] = 5; vals[1] = 6; vals[2] = 7;
    int *ip = vals;
    print_i32(*(ip + 2));           /* 7 */
    print_i32(*(vals + 1));         /* 6 */
    int **ipp = &ip;
    (*ipp)++;
    print_i32(**ipp);               /* 6 */
    print_i32(*ipp[0]);             /* 6 */
}
