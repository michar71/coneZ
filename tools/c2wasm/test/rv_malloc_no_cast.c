/* The allocator returns void *: its result converts to any pointer without
 * a cast (assigning a plain integer to a pointer is still an error, see
 * reject_int_to_ptr.c). */
// EXPECTED:
// 104
// 1
#include <conez_api.h>
struct N { int v; struct N *next; };
void setup(void) {
    int *p = malloc(8);
    p[0] = 3; p[1] = 4;
    int *q;
    q = malloc(4 * sizeof(int));
    q[3] = p[0] + p[1];
    char *s = calloc(4, 1);
    s[0] = 'a';
    struct N *n = malloc(sizeof(struct N));
    n->v = q[3]; n->next = 0;
    print_i32(n->v + s[0]);
    q = realloc(q, 64);
    print_i32(q != 0);
    free(p); free(q); free(s); free(n);
}
