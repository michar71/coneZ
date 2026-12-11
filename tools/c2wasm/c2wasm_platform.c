/*
 * c2wasm_platform.c — embedded platform implementations
 * Only compiled when C2WASM_EMBEDDED is defined.
 */
#ifdef C2WASM_EMBEDDED

#include "c2wasm.h"
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* --- Callback state --- */
cw_diag_fn cw_on_error = NULL;
cw_diag_fn cw_on_info  = NULL;
void *cw_cb_ctx = NULL;
jmp_buf cw_bail;

/* --- Memory wrappers --- */
/* All allocation failures longjmp via cw_fatal so callers can use the result
 * without a NULL check. cw_free tolerates NULL. */
void *cw_malloc(size_t n) {
    void *p = malloc(n);
    if (!p) cw_fatal("out of memory (malloc %u)", (unsigned)n);
    return p;
}
void *cw_realloc(void *p, size_t n) {
    void *q = realloc(p, n);
    if (!q && n) cw_fatal("out of memory (realloc %u)", (unsigned)n);
    return q;
}
void *cw_calloc(size_t n, size_t s) {
    void *p = calloc(n, s);
    if (!p && n && s) cw_fatal("out of memory (calloc %u*%u)", (unsigned)n, (unsigned)s);
    return p;
}
void  cw_free(void *p)              { free(p); }

/* --- Diagnostics ---
 *
 * The host's callback prints, and printing is expensive in stack: on the
 * device it is a second vsnprintf plus the console, telnet and log sinks,
 * about 2 KB. The parser calls in here from the bottom of its recursion, on
 * an 8 KB task stack. So during a compile nothing is printed where it is
 * found: the text is formatted straight into a queue (one vsnprintf, no
 * buffer on the stack) and c2wasm_compile_buffer() hands the queue to the
 * callback between top-level declarations, where the stack is shallow.
 * cw_fatal() does the same and unwinds to c2wasm_compile_buffer() first.
 * Outside a compile, or if the queue could not be allocated, a message is
 * reported at once as before. */

#define CW_DIAG_Q_SIZE   2048
#define CW_DIAG_MSG_MAX  256

char *cw_stack_floor = NULL;
jmp_buf cw_inner_bail;
int cw_inner_armed = 0;

static char *diag_q;        /* [kind][text NUL] ... */
static int diag_len;
static int diag_dropped;

static void diag_emit(int kind, const char *msg) {
    cw_diag_fn fn = (kind == 'E') ? cw_on_error : cw_on_info;
    if (fn) fn(msg, cw_cb_ctx);
}

void cw_diag_begin(void) {
    free(diag_q);
    diag_q = (char *)malloc(CW_DIAG_Q_SIZE);    /* NULL is fine: direct mode */
    diag_len = 0;
    diag_dropped = 0;
}

void cw_diag_flush(void) {
    int i = 0;
    while (i < diag_len) {
        int kind = diag_q[i++];
        diag_emit(kind, diag_q + i);
        i += (int)strlen(diag_q + i) + 1;
    }
    diag_len = 0;
    if (diag_dropped) {
        diag_dropped = 0;
        diag_emit('E', "(more messages for this function were not shown)\n");
    }
}

void cw_diag_end(void) {
    cw_inner_armed = 0;
    cw_diag_flush();
    free(diag_q);
    diag_q = NULL;
}

/* "file:line: label: " + the formatted message + newline when label is
 * given, else just the formatted message. Returns the length. */
static int diag_format(char *dst, const char *file, int line, const char *label,
                       const char *fmt, va_list ap) {
    int n = 0;
    if (label) {
        n = snprintf(dst, CW_DIAG_MSG_MAX, "%s:%d: %s: ", file, line, label);
        if (n < 0) n = 0;
        if (n > CW_DIAG_MSG_MAX - 2) n = CW_DIAG_MSG_MAX - 2;
    }
    int room = CW_DIAG_MSG_MAX - n;
    int m = vsnprintf(dst + n, (size_t)room, fmt, ap);
    if (m < 0) m = 0;
    int cut = (m >= room);
    n += m;
    if (n > CW_DIAG_MSG_MAX - 1) n = CW_DIAG_MSG_MAX - 1;
    if (label) {
        if (n > CW_DIAG_MSG_MAX - 2) n = CW_DIAG_MSG_MAX - 2;
        dst[n++] = '\n';
    } else if (cut && n > 0) {
        dst[n - 1] = '\n';      /* these bring their own newline: a cut one lost it */
    }
    dst[n] = 0;
    return n;
}

static CW_NOINLINE void diag_direct(int kind, const char *file, int line, const char *label,
                                    const char *fmt, va_list ap) {
    char buf[CW_DIAG_MSG_MAX];
    diag_format(buf, file, line, label, fmt, ap);
    diag_emit(kind, buf);
}

static void diag_put(int kind, int is_fatal, const char *file, int line, const char *label,
                     const char *fmt, va_list ap) {
    if (!diag_q) {
        diag_direct(kind, file, line, label, fmt, ap);
        return;
    }
    /* an ordinary message leaves room for one last fatal one */
    int need = 1 + CW_DIAG_MSG_MAX + (is_fatal ? 0 : CW_DIAG_MSG_MAX + 1);
    if (diag_len + need > CW_DIAG_Q_SIZE) {
        diag_dropped = 1;
        return;
    }
    diag_q[diag_len] = (char)kind;
    diag_len += 2 + diag_format(diag_q + diag_len + 1, file, line, label, fmt, ap);
}

void cw_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    diag_put('E', 0, NULL, 0, NULL, fmt, ap);
    va_end(ap);
    had_error = 1;
}

void cw_info(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    diag_put('I', 0, NULL, 0, NULL, fmt, ap);
    va_end(ap);
}

void cw_warn(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    diag_put('I', 0, NULL, 0, NULL, fmt, ap);
    va_end(ap);
}

void cw_vreport(int is_error, const char *file, int line, const char *fmt, va_list ap) {
    diag_put(is_error ? 'E' : 'I', 0, file, line, is_error ? "error" : "warning", fmt, ap);
}

void cw_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    diag_put('E', 1, NULL, 0, NULL, fmt, ap);
    va_end(ap);
    had_error = 1;
    if (cw_inner_armed)
        longjmp(cw_inner_bail, 1);      /* c2wasm_compile_buffer() reports and bails */
    cw_diag_flush();
    longjmp(cw_bail, 1);
}

#endif /* C2WASM_EMBEDDED */
