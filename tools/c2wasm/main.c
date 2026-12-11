/*
 * main.c — c2wasm driver: global state, argument parsing, top-level compile
 */
#include "c2wasm.h"

/* Global compiler state */
#ifdef C2WASM_EMBEDDED
Symbol *syms;
FuncCtx *func_bufs;
CtrlEntry *ctrl_stk;
char *data_buf;
#else
Symbol syms[MAX_SYMS];
FuncCtx func_bufs[MAX_FUNCS + 1];
CtrlEntry ctrl_stk[MAX_CTRL];
char data_buf[MAX_STRINGS];
#endif
int nsym;
int cur_scope;
int nfuncs;
int cur_func;
int ctrl_sp;
int block_depth;
int data_len;

char *source;
int src_len;
int src_pos;
int line_num;
char *src_file;

/* The whole source file: `source` moves between it, included files and
 * macro bodies while lexing, this is what gets freed. */
static char *main_source;

int tok;
int tok_ival;
int64_t tok_i64;
int tok_int_is_64;
int tok_int_unsigned;
float tok_fval;
double tok_dval;
int tok_slen;

int had_error;
static int n_errors;        /* error messages so far in this compile */

int has_setup;
int has_loop;
int type_had_const;
int type_had_unsigned;
int type_last_struct_id;
int cw_type_static;
int cw_no_side_effects;

int cw_nuser_globals;
uint8_t cw_callgraph[MAX_FUNCS][(MAX_FUNCS + 7) / 8];

FoldSlot fold_p, fold_a, fold_b;
const char *cw_include_root;

/* ================================================================
 *  Diagnostics
 * ================================================================ */

void error_fmt(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    cw_vreport(1, src_file ? src_file : "<input>", line_num, fmt, ap);
    va_end(ap);
    had_error = 1;
    if (++n_errors >= CW_MAX_ERRORS)
        cw_fatal("%s:%d: error: too many errors (%d), stopping\n",
                 src_file ? src_file : "<input>", line_num, CW_MAX_ERRORS);
}

void error_at(const char *msg) {
    error_fmt("%s", msg);
}

/* The host's stack is nearly used up (cw_stack_tight). */
CW_NOINLINE void cw_stack_fatal(void) {
    cw_fatal("%s:%d: error: code nested too deeply for the compiler's stack here "
             "(split the expression, or move nested code into a function)\n",
             src_file ? src_file : "<input>", line_num);
}

void warn_fmt(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    cw_vreport(0, src_file ? src_file : "<input>", line_num, fmt, ap);
    va_end(ap);
}

/* ================================================================
 *  Symbol table
 * ================================================================ */

/* Look a name up as a variable, function or import: innermost scope first.
 * Macros are not found here -- the lexer expands them, and a name that
 * reaches the parser is never a macro reference. A function of the ConeZ
 * API enters the table here, the first time it is named. */
Symbol *find_sym(const char *name) {
    for (int i = nsym - 1; i >= 0; i--) {
        Symbol *s = &syms[i];
        if (s->kind == SYM_DEFINE || s->kind == SYM_DEAD) continue;
        if (s->scope <= cur_scope && strcmp(s->name, name) == 0) return s;
    }
    return cw_api_lookup(name);
}

Symbol *find_sym_kind(const char *name, SymKind kind) {
    for (int i = nsym - 1; i >= 0; i--)
        if (syms[i].kind == kind && strcmp(syms[i].name, name) == 0)
            return &syms[i];
    return NULL;
}

/* Heap blocks owned by a local variable while code that can end the compile
 * runs. In the embedded build cw_fatal() is a longjmp out of the compiler,
 * so nobody would free them: c2wasm_reset() frees whatever is still held. */
#define CW_MAX_HELD 48     /* nested for-loops and nested scratch compiles hold one each */
static void *held[CW_MAX_HELD];

void *cw_hold(void *p) {
    for (int i = 0; i < CW_MAX_HELD; i++)
        if (!held[i]) { held[i] = p; break; }
    return p;
}

void cw_unhold(void *p) {
    for (int i = 0; i < CW_MAX_HELD; i++)
        if (held[i] == p) { held[i] = NULL; break; }
}

static void sym_room(void) {
    if (nsym >= MAX_SYMS)
        cw_fatal("%s:%d: error: too many symbols (limit %d)\n",
                 src_file ? src_file : "<input>", line_num, MAX_SYMS);
}

static Symbol *new_sym(SymKind kind, CType ct) {
    sym_room();
    Symbol *s = &syms[nsym++];
    memset(s, 0, sizeof(*s));
    s->kind = kind;
    s->ctype = ct;
    s->type_info = type_base(ct);
    s->imp_id = -1;
    s->scope = cur_scope;
    return s;
}

Symbol *add_sym(const char *name, SymKind kind, CType ct) {
    size_t n = strlen(name);
    sym_room();                              /* may end the compile: before anything is allocated */
    char *copy = (char *)cw_malloc(n + 1);   /* before the slot is taken */
    memcpy(copy, name, n + 1);
    Symbol *s = new_sym(kind, ct);
    s->name = copy;
    s->name_owned = 1;
    return s;
}

/* For names that are string constants (the API import table). */
Symbol *add_sym_static(const char *name, SymKind kind, CType ct) {
    Symbol *s = new_sym(kind, ct);
    s->name = (char *)name;
    s->name_owned = 0;
    return s;
}

void cw_sym_release(Symbol *s) {
    if (s->name_owned) cw_free(s->name);
    cw_free(s->macro_val);
    s->name = (char *)"";
    s->name_owned = 0;
    s->macro_val = NULL;
}

/* Leave a scope: forget every symbol declared deeper than target_scope.
 * The table is compacted rather than cut at the first survivor, because
 * symbols of scope 0 can be added while a function is being compiled (a
 * #define in a function body, the function's own symbol after its
 * parameters) and must not shield the locals in front of them. */
void cw_pop_scope(int target_scope) {
    int w = 0;
    for (int r = 0; r < nsym; r++) {
        if (syms[r].scope > target_scope) {
            cw_sym_release(&syms[r]);
            continue;
        }
        if (w != r) syms[w] = syms[r];
        w++;
    }
    nsym = w;
}

/* ================================================================
 *  Data section, locals, frames
 * ================================================================ */

/* Globals, static locals and string literals share one buffer. */
static void data_full(int need) {
    error_fmt("global data is full: %d bytes are in use and this needs %d more (the limit is %d)",
              data_len - CW_DATA_BASE, need, MAX_STRINGS - CW_DATA_BASE);
}

int add_string(const char *s, int len) {
    if (len < 0 || data_len + len + 1 > MAX_STRINGS) { data_full(len + 1); return CW_DATA_BASE; }
    int off = data_len;
    memcpy(data_buf + data_len, s, len);
    data_buf[data_len + len] = 0;
    data_len += len + 1;
    return off;
}

/* Reserve zeroed bytes in the data section; returns their address. */
int add_data_zeros(int size, int align) {
    if (align < 1) align = 1;
    int off = (data_len + (align - 1)) & ~(align - 1);
    if (size < 0 || size > MAX_STRINGS || off > MAX_STRINGS - size) {
        data_full(size);
        return CW_DATA_BASE;
    }
    if (off > data_len) memset(data_buf + data_len, 0, off - data_len);
    memset(data_buf + off, 0, size);
    data_len = off + size;
    return off;
}

int alloc_local(uint8_t wtype) {
    FuncCtx *f = &func_bufs[cur_func];
    if (f->nlocals >= CW_MAX_LOCALS)
        cw_fatal("%s:%d: error: too many local variables in one function (limit %d)\n",
                 src_file ? src_file : "<input>", line_num, CW_MAX_LOCALS);
    int idx = f->nparams + f->nlocals;
    f->tmp_state[f->nlocals] = 0;
    f->local_types[f->nlocals++] = wtype;
    return idx;
}

int cw_tmp_get(uint8_t wtype) {
    FuncCtx *f = &func_bufs[cur_func];
    for (int i = 0; i < f->nlocals; i++) {
        if (f->tmp_state[i] == 1 && f->local_types[i] == wtype) {
            f->tmp_state[i] = 2;
            return f->nparams + i;
        }
    }
    int idx = alloc_local(wtype);
    f->tmp_state[idx - f->nparams] = 2;
    return idx;
}

void cw_tmp_put(int idx) {
    FuncCtx *f = &func_bufs[cur_func];
    int i = idx - f->nparams;
    if (i >= 0 && i < f->nlocals && f->tmp_state[i] == 2) f->tmp_state[i] = 1;
}

/* The local that holds the base of the current function's frame. */
int cw_fp_local(void) {
    FuncCtx *f = &func_bufs[cur_func];
    if (f->fp_local < 0) f->fp_local = alloc_local(WASM_I32);
    return f->fp_local;
}

/* Reserve bytes in the current function's frame; returns the offset. */
int cw_frame_alloc(int size, int align) {
    FuncCtx *f = &func_bufs[cur_func];
    if (align < 1) align = 1;
    if (align > 8) align = 8;
    int off = (f->frame_size + (align - 1)) & ~(align - 1);
    if (size < 0 || size > CW_MAX_OBJECT || off > CW_MAX_OBJECT - size) {
        error_fmt("local variables of '%s' are too large (the limit is %d bytes)",
                  f->name ? f->name : "?", CW_MAX_OBJECT);
        return 0;
    }
    f->frame_size = off + size;
    (void)cw_fp_local();
    return off;
}

void cw_add_ret_site(void) {
    FuncCtx *f = &func_bufs[cur_func];
    if (f->nret_sites >= f->ret_cap) {
        int ncap = f->ret_cap ? f->ret_cap * 2 : 8;
        f->ret_sites = (int *)cw_realloc(f->ret_sites, (size_t)ncap * sizeof(int));
        f->ret_cap = ncap;
    }
    f->ret_sites[f->nret_sites++] = f->code.len;
}

/* ================================================================
 *  Compile
 * ================================================================ */

static void func_ctx_init(FuncCtx *f) {
    buf_init(&f->code);
    f->name = NULL;
    f->nparams = 0;
    f->nlocals = 0;
    f->ncall_fixups = 0;
    f->return_type = CT_VOID;
    f->frame_size = 0;
    f->fp_local = -1;
    f->ret_sites = NULL;
    f->nret_sites = 0;
    f->ret_cap = 0;
    f->sw_pass_local = -1;
}

static void compiler_state_init(void) {
    nsym = 0;
    cur_scope = 0;
    nfuncs = 0;
    cur_func = CW_SCRATCH_FUNC;   /* no function yet: stray code goes nowhere */
    ctrl_sp = 0;
    block_depth = 0;
    /* addresses below CW_DATA_BASE are never handed out: no object is at NULL */
    memset(data_buf, 0, CW_DATA_BASE);
    data_len = CW_DATA_BASE;
    had_error = 0;
    n_errors = 0;
    has_setup = 0;
    has_loop = 0;
    type_had_const = 0;
    type_had_unsigned = 0;
    type_last_struct_id = -1;
    cw_type_static = 0;
    cw_no_side_effects = 0;
    n_struct_types = 0;
    fold_reset();
    memset(imp_used, 0, sizeof(imp_used));
    memset(cw_callgraph, 0, sizeof(cw_callgraph));
    cw_nuser_globals = 0;
    for (int i = 0; i <= MAX_FUNCS; i++)
        func_ctx_init(&func_bufs[i]);
}

void cw_compile(void) {
    lex_init();
    preproc_init();
    type_init();
    expr_init();
    stmt_init();
    next_token();
    while (tok != TOK_EOF && !had_error) {
        parse_top_level();
        cw_diag_flush();    /* report what was found, now that the stack is shallow */
    }
    lex_reset();   /* back to the main source: an error may have left us inside an include */

    /* Check for forward-declared but undefined functions. (Not after an
     * error: the definition may simply not have been reached.) */
    for (int i = 0; i < nsym && !had_error; i++) {
        if (syms[i].kind == SYM_FUNC && !syms[i].is_defined) {
            cw_error("%s: error: function '%s' declared but not defined\n",
                     src_file ? src_file : "<input>", syms[i].name);
            had_error = 1;
        }
    }
}

/* ================================================================
 *  Library API
 * ================================================================ */

static CW_NOINLINE Buf compile_buffer(const char *src, int len, const char *filename) {
    Buf result;
    buf_init(&result);

#ifdef C2WASM_EMBEDDED
    syms = (Symbol *)cw_calloc(MAX_SYMS, sizeof(Symbol));
    func_bufs = (FuncCtx *)cw_calloc(MAX_FUNCS + 1, sizeof(FuncCtx));
    ctrl_stk = (CtrlEntry *)cw_calloc(MAX_CTRL, sizeof(CtrlEntry));
    data_buf = (char *)cw_calloc(MAX_STRINGS, 1);
    struct_types = (StructType *)cw_calloc(MAX_STRUCT_TYPES, sizeof(StructType));
#endif

    main_source = (char *)cw_malloc((size_t)len + 1);
    memcpy(main_source, src, (size_t)len);
    main_source[len] = 0;
    source = main_source;
    src_len = len;
    src_pos = 0;
    line_num = 1;
    src_file = filename ? (char *)filename : NULL;

    compiler_state_init();
    cw_compile();

    if (had_error) {
        return result;  /* len == 0 signals error */
    }

    if (!has_setup && !has_loop) {
        cw_error("c2wasm: no setup() or loop() function defined\n");
        had_error = 1;
        return result;
    }

    result = assemble_to_buf();
    if (had_error) {
        buf_free(&result);
        buf_init(&result);
    }
    return result;
}

Buf c2wasm_compile_buffer(const char *src, int len, const char *filename) {
#ifdef C2WASM_EMBEDDED
    cw_diag_begin();
    if (setjmp(cw_inner_bail) != 0) {
        /* cw_fatal() somewhere below. Its message is in the queue: report
         * it from here, where the stack is shallow again, then leave the
         * way the host expects a fatal error to. */
        cw_diag_end();
        longjmp(cw_bail, 1);
    }
    cw_inner_armed = 1;
#endif
    Buf result = compile_buffer(src, len, filename);
#ifdef C2WASM_EMBEDDED
    cw_diag_end();
#endif
    return result;
}

void c2wasm_reset(void) {
    lex_reset();
    preproc_reset();
    assemble_reset();
    stmt_init();
    for (int i = 0; i < CW_MAX_HELD; i++) {
        cw_free(held[i]);
        held[i] = NULL;
    }
    /* Free any allocated code buffers and names */
#ifdef C2WASM_EMBEDDED
    if (func_bufs)
#endif
    {
        for (int i = 0; i <= MAX_FUNCS; i++) {
            buf_free(&func_bufs[i].code);
            cw_free(func_bufs[i].name);
            func_bufs[i].name = NULL;
            cw_free(func_bufs[i].ret_sites);
            func_bufs[i].ret_sites = NULL;
            func_bufs[i].nret_sites = func_bufs[i].ret_cap = 0;
        }
    }
#ifdef C2WASM_EMBEDDED
    if (syms)
#endif
    {
        for (int i = 0; i < nsym; i++)
            cw_sym_release(&syms[i]);
    }
#ifdef C2WASM_EMBEDDED
    cw_free(syms); syms = NULL;
    cw_free(func_bufs); func_bufs = NULL;
    cw_free(ctrl_stk); ctrl_stk = NULL;
    cw_free(data_buf); data_buf = NULL;
    cw_free(struct_types); struct_types = NULL;
#endif
    nfuncs = 0;
    nsym = 0;
    cur_scope = 0;
    cur_func = 0;
    ctrl_sp = 0;
    block_depth = 0;
    data_len = 0;
    had_error = 0;
    n_errors = 0;
    has_setup = 0;
    has_loop = 0;
    type_had_const = 0;
    type_had_unsigned = 0;
    type_last_struct_id = -1;
    cw_type_static = 0;
    cw_no_side_effects = 0;
    n_struct_types = 0;
    memset(imp_used, 0, sizeof(imp_used));
    cw_free(main_source);
    main_source = NULL;
    source = NULL;
    src_len = 0;
    src_pos = 0;
    line_num = 0;
    src_file = NULL;
}

const char *c2wasm_version_string(void) {
    static char buf[64];
    snprintf(buf, sizeof(buf), "c2wasm %d.%02d.%04d (API %d, %d imports)",
             C2WASM_VERSION_MAJOR, C2WASM_VERSION_MINOR, BUILD_NUMBER,
             CONEZ_API_VERSION, IMP_COUNT);
    return buf;
}

/* ================================================================
 *  Standalone main()
 * ================================================================ */

#ifndef C2WASM_EMBEDDED

#ifndef _WIN32
#include <sys/stat.h>
#endif

/* Read the whole source. The size is not asked for first: the input may
 * be a pipe or /dev/stdin, which has none. */
#define CW_MAX_SOURCE (64 * 1024 * 1024)
static char *read_file(const char *path, int *out_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) { fprintf(stderr, "c2wasm: cannot open '%s'\n", path); exit(1); }
    size_t cap = 65536, len = 0;
    char *buf = malloc(cap + 1);
    for (;;) {
        if (!buf) { fprintf(stderr, "c2wasm: out of memory\n"); fclose(fp); exit(1); }
        len += fread(buf + len, 1, cap - len, fp);
        if (len < cap) break;
        if (cap >= CW_MAX_SOURCE) {
            fprintf(stderr, "c2wasm: '%s' is too large\n", path);
            fclose(fp); free(buf); exit(1);
        }
        cap *= 2;
        char *nb = realloc(buf, cap + 1);
        if (!nb) free(buf);
        buf = nb;
    }
    if (ferror(fp)) {
        fprintf(stderr, "c2wasm: read error on '%s'\n", path);
        fclose(fp); free(buf); exit(1);
    }
    buf[len] = 0;
    fclose(fp);
    *out_len = (int)len;
    return buf;
}

static void usage(FILE *to) {
    fprintf(to,
            "Usage: c2wasm <input.c> [-o output.wasm]\n"
            "       c2wasm --version\n"
            "Compiles one C source file to a WebAssembly module for ConeZ.\n"
            "Without -o the module is written next to the source, with .c\n"
            "replaced by .wasm. A failed compile leaves no module behind.\n");
}

/* Do the two names refer to the same file? */
static int same_file(const char *a, const char *b) {
    if (strcmp(a, b) == 0) return 1;
#ifndef _WIN32
    struct stat sa, sb;
    if (stat(a, &sa) == 0 && stat(b, &sb) == 0)
        return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
    return 0;
}

/* Remove an earlier module of that name, so that after a failed compile
 * there is none (a stale one would look like the result). Only an
 * ordinary file: never a device such as /dev/null, and never a link. */
static void remove_old_output(const char *path) {
#ifndef _WIN32
    struct stat st;
    if (lstat(path, &st) == 0 && S_ISREG(st.st_mode)) remove(path);
#else
    remove(path);
#endif
}

int main(int argc, char **argv) {
    const char *infile = NULL;
    const char *outfile = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
            printf("c2wasm %d.%02d.%04d (API %d, %d imports)\n",
                   C2WASM_VERSION_MAJOR, C2WASM_VERSION_MINOR, BUILD_NUMBER,
                   CONEZ_API_VERSION, IMP_COUNT);
            return 0;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "c2wasm: -o needs a file name\n"); return 1; }
            if (outfile) { fprintf(stderr, "c2wasm: -o given twice\n"); return 1; }
            outfile = argv[++i];
        } else if (argv[i][0] != '-') {
            if (infile) {
                fprintf(stderr, "c2wasm: one input file at a time ('%s' and '%s')\n", infile, argv[i]);
                return 1;
            }
            infile = argv[i];
        } else {
            fprintf(stderr, "c2wasm: unknown option '%s' (try --help)\n", argv[i]);
            return 1;
        }
    }

    if (!infile) {
        usage(stderr);
        return 1;
    }

    /* Default output: the input's name with .c replaced by .wasm (or
     * .wasm added), however long the path is. */
    char *default_out = NULL;
    if (!outfile) {
        size_t len = strlen(infile);
        if (len > 2 && strcmp(infile + len - 2, ".c") == 0) len -= 2;
        default_out = malloc(len + 6);
        if (!default_out) { fprintf(stderr, "c2wasm: out of memory\n"); return 1; }
        memcpy(default_out, infile, len);
        memcpy(default_out + len, ".wasm", 6);
        outfile = default_out;
    }
    if (same_file(infile, outfile)) {
        fprintf(stderr, "c2wasm: the output file '%s' is the input file\n", outfile);
        free(default_out);
        return 1;
    }
    remove_old_output(outfile);

    char *file_name = strdup(infile);
    if (!file_name) { fprintf(stderr, "c2wasm: out of memory\n"); free(default_out); return 1; }
    src_file = file_name;
    main_source = read_file(infile, &src_len);
    source = main_source;
    src_pos = 0;
    line_num = 1;

    compiler_state_init();
    cw_compile();

    int ret = 0;

    if (had_error) {
        fprintf(stderr, "c2wasm: compilation failed\n");
        ret = 1;
        goto cleanup;
    }

    if (!has_setup && !has_loop) {
        fprintf(stderr, "c2wasm: no setup() or loop() function defined\n");
        ret = 1;
        goto cleanup;
    }

    assemble(outfile);
    if (had_error) {
        remove_old_output(outfile);     /* a partly written module */
        fprintf(stderr, "c2wasm: compilation failed\n");
        ret = 1;
    }

cleanup:
    c2wasm_reset();
    free(file_name);
    free(default_out);
    return ret;
}

#endif /* !C2WASM_EMBEDDED */
