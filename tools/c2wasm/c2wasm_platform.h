/*
 * c2wasm_platform.h — platform abstraction for standalone vs embedded use
 *
 * In standalone mode (default): all macros resolve to libc calls (zero overhead).
 * In embedded mode (C2WASM_EMBEDDED): function pointers + longjmp for fatal errors.
 */
#ifndef C2WASM_PLATFORM_H
#define C2WASM_PLATFORM_H

#include <stddef.h>
#include <stdarg.h>
#include <setjmp.h>

#ifdef C2WASM_EMBEDDED

/* --- Diagnostic callbacks --- */
typedef void (*cw_diag_fn)(const char *msg, void *ctx);
extern cw_diag_fn cw_on_error;
extern cw_diag_fn cw_on_info;
extern void *cw_cb_ctx;
extern jmp_buf cw_bail;

/* --- Memory --- */
void *cw_malloc(size_t n);
void *cw_realloc(void *p, size_t n);
void *cw_calloc(size_t n, size_t sz);
void  cw_free(void *p);

/* --- Diagnostics --- */
void  cw_error(const char *fmt, ...);    /* sets had_error, calls on_error */
void  cw_info(const char *fmt, ...);     /* calls on_info */
void  cw_warn(const char *fmt, ...);     /* calls on_info (for #warning) */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn))
#elif defined(_MSC_VER)
__declspec(noreturn)
#endif
void  cw_fatal(const char *fmt, ...);    /* calls on_error + longjmp */
void  cw_vreport(int is_error, const char *file, int line, const char *fmt, va_list ap);

/* Messages are queued during a compile and reported between top-level
 * declarations (see c2wasm_platform.c). */
void  cw_diag_begin(void);
void  cw_diag_flush(void);
void  cw_diag_end(void);
extern jmp_buf cw_inner_bail;            /* cw_fatal() -> c2wasm_compile_buffer() */
extern int cw_inner_armed;

/* --- Stack guard ---
 * The host may set cw_stack_floor to the lowest address of the stack the
 * compiler runs on (the firmware does: the shell task has 8 KB). The
 * parser's recursion points then stop with an error when fewer than `need`
 * bytes are left, whatever mix of statements and expressions got them
 * there. NULL (the default) means not known: only the nesting-depth limits
 * apply. */
extern char *cw_stack_floor;
#if defined(__GNUC__) || defined(__clang__)
#define cw_stack_tight(need) \
    (cw_stack_floor && (char *)__builtin_frame_address(0) - cw_stack_floor < (need))
#else
#define cw_stack_tight(need) 0
#endif

/* --- Symbol prefixes to avoid link conflicts with bas2wasm --- */
#define buf_init       cw_buf_init
#define buf_grow       cw_buf_grow
#define buf_byte       cw_buf_byte
#define buf_bytes      cw_buf_bytes
#define buf_free       cw_buf_free
#define buf_uleb       cw_buf_uleb
#define buf_sleb       cw_buf_sleb
#define buf_sleb64     cw_buf_sleb64
#define buf_f32        cw_buf_f32
#define buf_f64        cw_buf_f64
#define buf_str        cw_buf_str
#define buf_section    cw_buf_section

/* Shared global/function names — prefix to avoid collisions */
#define source         cw_source
#define src_len        cw_src_len
#define src_pos        cw_src_pos
#define line_num       cw_line_num
#define had_error      cw_had_error
#define tok            cw_tok
#define data_buf       cw_data_buf
#define data_len       cw_data_len
#define cur_func       cw_cur_func
#define func_bufs      cw_func_bufs
#define nfuncs         cw_nfuncs
#define ctrl_stk       cw_ctrl_stk
#define ctrl_sp        cw_ctrl_sp
#define block_depth    cw_block_depth
#define imp_used       cw_imp_used
#define imp_defs       cw_imp_defs
#define expr           cw_expr
#define assemble_to_buf cw_assemble_to_buf
#define assemble       cw_assemble
#define syms           cw_syms
#define nsym           cw_nsym
#define cur_scope      cw_cur_scope
#define has_setup      cw_has_setup
#define has_loop       cw_has_loop
#define type_had_const     cw_type_had_const
#define type_had_unsigned  cw_type_had_unsigned
#define src_file       cw_src_file
#define fold_p         cw_fold_p
#define fold_a         cw_fold_a
#define fold_b         cw_fold_b

/* Every other function and variable the compiler shares between its files.
 * Unprefixed, `accept` (lexer.c) was the sockets call's name: the simulator
 * exported it and libcrypto, libgio and libdbus were bound to the lexer.
 * test/run_emb.sh fails if an external symbol of the embedded build has
 * neither the cw_ nor the c2wasm_ prefix -- add a line here for a new one. */
#define accept               cw_accept
#define add_data_zeros       cw_add_data_zeros
#define add_string           cw_add_string
#define add_sym              cw_add_sym
#define add_sym_static       cw_add_sym_static
#define alloc_local          cw_alloc_local
#define assemble_reset       cw_assemble_reset
#define assignment_expr      cw_assignment_expr
#define error_at             cw_error_at
#define error_fmt            cw_error_fmt
#define expect               cw_expect
#define expr_init            cw_expr_init
#define find_sym             cw_find_sym
#define find_sym_kind        cw_find_sym_kind
#define is_type_keyword      cw_is_type_keyword
#define lex_init             cw_lex_init
#define lex_reset            cw_lex_reset
#define next_token           cw_next_token
#define n_struct_types       cw_n_struct_types
#define parse_block          cw_parse_block
#define parse_ptr_stars      cw_parse_ptr_stars
#define parse_stmt           cw_parse_stmt
#define parse_top_level      cw_parse_top_level
#define parse_type_name      cw_parse_type_name
#define parse_type_spec      cw_parse_type_spec
#define preproc_init         cw_preproc_init
#define preproc_line         cw_preproc_line
#define preproc_reset        cw_preproc_reset
#define preproc_skipping     cw_preproc_skipping
#define set_macro_val        cw_set_macro_val
#define stmt_init            cw_stmt_init
#define struct_add_field     cw_struct_add_field
#define struct_find          cw_struct_find
#define struct_find_field    cw_struct_find_field
#define struct_register      cw_struct_register
#define struct_types         cw_struct_types
#define synchronize          cw_synchronize
#define tok_dval             cw_tok_dval
#define tok_fval             cw_tok_fval
#define tok_i64              cw_tok_i64
#define tok_int_is_64        cw_tok_int_is_64
#define tok_int_unsigned     cw_tok_int_unsigned
#define tok_ival             cw_tok_ival
#define tok_name             cw_tok_name
#define tok_slen             cw_tok_slen
#define tok_sval             cw_tok_sval
#define type_alignof         cw_type_alignof
#define type_array           cw_type_array
#define type_base            cw_type_base
#define type_base_ctype      cw_type_base_ctype
#define type_base_struct     cw_type_base_struct
#define type_compatible      cw_type_compatible
#define type_decay           cw_type_decay
#define type_deref           cw_type_deref
#define type_element_size    cw_type_element_size
#define type_from_spec       cw_type_from_spec
#define type_init            cw_type_init
#define type_is_array        cw_type_is_array
#define type_is_pointer      cw_type_is_pointer
#define type_is_scalar       cw_type_is_scalar
#define type_is_struct       cw_type_is_struct
#define type_is_struct_ptr   cw_type_is_struct_ptr
#define type_last_struct_id  cw_type_last_struct_id
#define type_pointer         cw_type_pointer
#define type_sizeof          cw_type_sizeof
#define type_value_ctype     cw_type_value_ctype
#define warn_fmt             cw_warn_fmt

#else /* standalone */

#include <stdio.h>
#include <stdlib.h>

/* Checked allocators — abort on OOM so callers never see NULL. */
static inline void *cw_malloc(size_t n) {
    void *p = malloc(n);
    if (!p) { fprintf(stderr, "c2wasm: out of memory (malloc %u)\n", (unsigned)n); exit(1); }
    return p;
}
static inline void *cw_realloc(void *p, size_t n) {
    void *q = realloc(p, n);
    if (!q && n) { fprintf(stderr, "c2wasm: out of memory (realloc %u)\n", (unsigned)n); exit(1); }
    return q;
}
static inline void *cw_calloc(size_t n, size_t sz) {
    void *p = calloc(n, sz);
    if (!p && n && sz) { fprintf(stderr, "c2wasm: out of memory (calloc %u*%u)\n", (unsigned)n, (unsigned)sz); exit(1); }
    return p;
}
#define cw_free     free
#define cw_error(fmt, ...)  fprintf(stderr, fmt, ##__VA_ARGS__)
#define cw_info(fmt, ...)   printf(fmt, ##__VA_ARGS__)
#define cw_warn(fmt, ...)   fprintf(stderr, fmt, ##__VA_ARGS__)
#define cw_fatal(fmt, ...)  do { fprintf(stderr, fmt, ##__VA_ARGS__); exit(1); } while(0)
static inline void cw_vreport(int is_error, const char *file, int line, const char *fmt, va_list ap) {
    fprintf(stderr, "%s:%d: %s: ", file, line, is_error ? "error" : "warning");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
}
#define cw_diag_flush()       ((void)0)
#define cw_stack_tight(need)  0

#endif /* C2WASM_EMBEDDED */

#endif /* C2WASM_PLATFORM_H */
