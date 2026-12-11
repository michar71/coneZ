/*
 * lexer.c — C tokenizer for c2wasm
 */
#include "c2wasm.h"
#include <locale.h>

/* Token text lives in two buffers used alternately, so the text of the
 * previous token (cw_prev_sval) is still there after one next_token():
 * that is all the lookahead the parser needs to tell `name(` from `name`
 * without copying every identifier. In the firmware build they are on the
 * heap for the duration of a compile. */
#ifdef C2WASM_EMBEDDED
static char *sval_buf_a, *sval_buf_b;
static char sval_none[1];
char *tok_sval = sval_none;
#else
static char sval_buf_a[TOK_SVAL_MAX], sval_buf_b[TOK_SVAL_MAX];
char *tok_sval = sval_buf_a;
#endif

const char *cw_prev_sval(void) {
    return tok_sval == sval_buf_a ? sval_buf_b : sval_buf_a;
}

static int predefined_counter;
static char predefined_date[16];
static char predefined_time[16];

int cw_tok_int_has_u;       /* the last integer literal had a U suffix */
int cw_hdr_consts;          /* CW_HDR_xxx: which headers' constants are defined */

/* Nothing but blanks and comments since the start of the line: the only
 * place a '#' starts a directive. */
static int at_bol;
static int eof_seen;

/* Directive mode: the tokens of a #if / #elif line are being read (see
 * cw_lex_pp_token). The line's end is the end of input, false #if groups
 * are not skipped (the line being read may be an #elif inside one), and
 * names are kept in a buffer of their own so that the token the parser is
 * waiting for is not disturbed. */
static int pp_mode;
static int pp_base_sp;
static char *pp_saved_sval;
static char pp_sval[CW_MAX_IDENT + 1];

/* ---- Input stack -------------------------------------------------------
 *
 * `source` / `src_pos` / `src_len` describe the text being read: the source
 * file, an #include'd file, or the replacement text of a macro. Entering an
 * include or expanding a macro pushes the text being read and switches to
 * the new one; reaching its end pops back. Nothing is copied or spliced, so
 * a token can never be glued together from two inputs.
 *
 * The macro frames on the stack are exactly the macros being expanded, and
 * a macro is not expanded again inside its own expansion (C11 6.10.3.4p2):
 * `#define STEP (STEP + 1)` leaves the inner STEP as an identifier. */

typedef struct {
    char *src;          /* the suspended (outer) text */
    int pos, len;
    int line;           /* outer line/file, restored when an include ends */
    char *file;
    char *macro;        /* text of the macro being expanded; NULL for an include */
    char *owned_text;   /* include: the file's contents (freed on pop) */
    char *owned_file;   /* include: its path (freed on pop) */
    int cond_base;      /* include: the includer's #if nesting (preproc.c) */
} InputFrame;

static InputFrame in_stk[CW_MAX_INPUT_DEPTH];
static int in_sp;
static int n_includes;      /* include frames on the stack */
static int n_expansions;    /* macro expansions so far in this compile */

/* `finished`: the input was read to its end (as opposed to dropped after
 * an error): an #if it left open is reported. */
static void input_pop(int finished) {
    InputFrame *f = &in_stk[in_sp - 1];
    if (!f->macro && finished) cw_pp_file_end(f->cond_base);   /* while the file is still current */
    in_sp--;
    source = f->src;
    src_pos = f->pos;
    src_len = f->len;
    if (!f->macro) {
        line_num = f->line;
        src_file = f->file;
        cw_free(f->owned_text);
        cw_free(f->owned_file);
        n_includes--;
    }
}

static int input_in_macro(void) {
    return in_sp > 0 && in_stk[in_sp - 1].macro != NULL;
}

static int macro_is_active(const char *text) {
    for (int i = 0; i < in_sp; i++)
        if (in_stk[i].macro && in_stk[i].macro == text) return 1;
    return 0;
}

static InputFrame *input_push(void) {
    InputFrame *f = &in_stk[in_sp++];
    f->src = source;
    f->pos = src_pos;
    f->len = src_len;
    f->line = line_num;
    f->file = src_file;
    f->macro = NULL;
    f->owned_text = NULL;
    f->owned_file = NULL;
    f->cond_base = 0;
    return f;
}

int cw_input_include_depth(void) { return n_includes; }

/* Start reading an #include'd file. Takes ownership of data and path. */
int cw_input_push_include(char *data, int len, char *path) {
    if (in_sp >= CW_MAX_INPUT_DEPTH) return 0;
    InputFrame *f = input_push();
    f->owned_text = data;
    f->owned_file = path;
    source = data;
    src_pos = 0;
    src_len = len;
    line_num = 1;
    src_file = path;
    n_includes++;
    f->cond_base = cw_pp_file_begin();
    at_bol = 1;
    return 1;
}

static char *addr_names;      /* NUL-separated list (see cw_scan_addr_taken) */
static int addr_names_len, addr_names_cap;

/* Back to the outermost text (the source file), freeing included files. */
void lex_reset(void) {
    while (in_sp > 0) input_pop(0);
    n_includes = 0;
    if (pp_mode) { tok_sval = pp_saved_sval; pp_mode = 0; }
    cw_free(addr_names);
    addr_names = NULL;
    addr_names_len = addr_names_cap = 0;
#ifdef C2WASM_EMBEDDED
    cw_free(sval_buf_a); sval_buf_a = NULL;
    cw_free(sval_buf_b); sval_buf_b = NULL;
    tok_sval = sval_none;
#endif
}

/* ---- Names whose address may be taken ----------------------------------
 *
 * A scalar local normally lives in a wasm local, which has no address. One
 * that has `&name` applied to it must live in memory from its declaration
 * on, so the compiler needs to know before it compiles the first use. The
 * text of each input is scanned for a unary '&' followed by a name when it
 * is loaded; a local or parameter with such a name gets a memory slot. The
 * scan is deliberately crude (it ignores scopes and #if): a false positive
 * only costs a little speed. */


int cw_addr_taken(const char *name) {
    int n = (int)strlen(name);
    for (int i = 0; i < addr_names_len; ) {
        int l = (int)strlen(addr_names + i);
        if (l == n && memcmp(addr_names + i, name, n) == 0) return 1;
        i += l + 1;
    }
    return 0;
}

static void addr_name_add(const char *p, int n) {
    if (n <= 0 || n > CW_MAX_IDENT) return;
    char tmp[CW_MAX_IDENT + 1];
    memcpy(tmp, p, n); tmp[n] = 0;
    if (cw_addr_taken(tmp)) return;
    if (addr_names_len + n + 1 > addr_names_cap) {
        int ncap = addr_names_cap ? addr_names_cap * 2 : 64;
        while (ncap < addr_names_len + n + 1) ncap *= 2;
        addr_names = (char *)cw_realloc(addr_names, ncap);
        addr_names_cap = ncap;
    }
    memcpy(addr_names + addr_names_len, tmp, n + 1);
    addr_names_len += n + 1;
}

void cw_scan_addr_taken(const char *s, int n) {
    /* prev: what the last token was. 'v' = something a binary operator can
     * follow (name, number, literal, ']'); ')' is kept apart because
     * `(int *)&x` and `(a) & x` look the same here; 0 = anything else. */
    int prev = 0;
    int i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { i++; continue; }
        if (c == '/' && i + 1 < n && s[i + 1] == '/') {
            while (i < n && s[i] != '\n') i++;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            i += 2;
            while (i < n && !(s[i] == '*' && i + 1 < n && s[i + 1] == '/')) i++;
            i += 2;
            continue;
        }
        if (c == '"' || c == '\'') {
            int q = c;
            i++;
            while (i < n && s[i] != q && s[i] != '\n') {
                if (s[i] == '\\' && i + 1 < n) i++;
                i++;
            }
            if (i < n && s[i] == q) i++;
            prev = 'v';
            continue;
        }
        if (cw_is_ident_char(c)) {
            int st = i;
            while (i < n && cw_is_ident_char((unsigned char)s[i])) i++;
            int l = i - st;
            /* after these keywords an '&' is the unary operator */
            if ((l == 6 && (!memcmp(s + st, "return", 6) || !memcmp(s + st, "sizeof", 6))) ||
                (l == 4 && (!memcmp(s + st, "case", 4) || !memcmp(s + st, "else", 4))) ||
                (l == 2 && !memcmp(s + st, "do", 2)))
                prev = 0;
            else
                prev = 'v';
            continue;
        }
        if (c == '&') {
            if (i + 1 < n && (s[i + 1] == '&' || s[i + 1] == '=')) { i += 2; prev = 0; continue; }
            i++;
            if (prev != 'v') {
                int j = i;
                while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '\r' ||
                                 s[j] == '\n' || s[j] == '(')) j++;
                if (j < n && cw_is_ident_start((unsigned char)s[j])) {
                    int st = j;
                    while (j < n && cw_is_ident_char((unsigned char)s[j])) j++;
                    int e = j;
                    while (j < n && (s[j] == ' ' || s[j] == '\t')) j++;
                    /* &a[i], &s.f, &p->f and &f() do not take a's address */
                    int postfix = j < n && (s[j] == '[' || s[j] == '.' || s[j] == '(' ||
                                            (s[j] == '-' && j + 1 < n && s[j + 1] == '>'));
                    if (!postfix) addr_name_add(s + st, e - st);
                }
            }
            prev = 0;
            continue;
        }
        prev = (c == ']') ? 'v' : (c == ')') ? ')' : 0;
        i++;
    }
}

void lex_init(void) {
    tok = 0;
    tok_ival = 0;
    tok_i64 = 0;
    tok_int_is_64 = 0;
    tok_int_unsigned = 0;
#ifdef C2WASM_EMBEDDED
    if (!sval_buf_a) sval_buf_a = (char *)cw_calloc(TOK_SVAL_MAX, 1);
    if (!sval_buf_b) sval_buf_b = (char *)cw_calloc(TOK_SVAL_MAX, 1);
#endif
    tok_sval = sval_buf_a;
    sval_buf_a[0] = 0;
    sval_buf_b[0] = 0;
    tok_slen = 0;
    in_sp = 0;
    n_includes = 0;
    n_expansions = 0;
    predefined_counter = 0;
    cw_tok_int_has_u = 0;
    cw_hdr_consts = 0;
    at_bol = 1;
    eof_seen = 0;
    pp_mode = 0;
    pp_base_sp = 0;
    cw_free(addr_names);
    addr_names = NULL;
    addr_names_len = addr_names_cap = 0;
    if (source) cw_scan_addr_taken(source, src_len);

    time_t now = time(NULL);
    struct tm *tmv = localtime(&now);
    if (tmv) {
        strftime(predefined_date, sizeof(predefined_date), "%b %d %Y", tmv);
        strftime(predefined_time, sizeof(predefined_time), "%H:%M:%S", tmv);
    } else {
        snprintf(predefined_date, sizeof(predefined_date), "Jan 01 1970");
        snprintf(predefined_time, sizeof(predefined_time), "00:00:00");
    }
}

/* ---- Predefined macros and built-in constants --------------------------- */

static const char *const predef_names[] = {
    "__LINE__", "__FILE__", "__DATE__", "__TIME__", "__COUNTER__",
    "__STDC__", "__STDC_VERSION__", "__STDC_HOSTED__", "__C2WASM__", NULL
};

int cw_lex_is_predefined(const char *name) {
    if (name[0] != '_' || name[1] != '_') return 0;
    for (int i = 0; predef_names[i]; i++)
        if (strcmp(name, predef_names[i]) == 0) return 1;
    return 0;
}

/* The constants that conez_api.h (and the standard headers it stands in
 * for) define. They are not in the symbol table: a name is looked up here
 * after the program's own macros, so a program may still #define its own.
 * Each is expanded like a macro with this replacement text. */
#define CW_STR2(x) #x
#define CW_STR(x) CW_STR2(x)
static const struct { const char *name; const char *text; int hdr; } builtin_consts[] = {
    {"true",               "1",                       CW_HDR_API | CW_HDR_BOOL},
    {"false",              "0",                       CW_HDR_API | CW_HDR_BOOL},
    {"NULL",               "((void *)0)",             CW_HDR_API | CW_HDR_NULL},
    {"M_PI",               "3.14159265358979323846",  CW_HDR_API | CW_HDR_MATH},
    {"CONEZ_API_VERSION",  CW_STR(CONEZ_API_VERSION), CW_HDR_API},
    {"WAIT_GT",            "0",  CW_HDR_API},
    {"WAIT_LT",            "1",  CW_HDR_API},
    {"WAIT_EQ",            "2",  CW_HDR_API},
    {"WAIT_NEQ",           "3",  CW_HDR_API},
    {"FILE_MODE_READ",     "0",  CW_HDR_API},
    {"FILE_MODE_WRITE",    "1",  CW_HDR_API},
    {"FILE_MODE_APPEND",   "2",  CW_HDR_API},
    {"FILE_MODE_RW",       "3",  CW_HDR_API},
    {"FILE_MODE_RW_TRUNC", "4",  CW_HDR_API},
    {"FILE_MODE_RW_APPEND","5",  CW_HDR_API},
    {"FILE_SEEK_SET",      "0",  CW_HDR_API},
    {"FILE_SEEK_CUR",      "1",  CW_HDR_API},
    {"FILE_SEEK_END",      "2",  CW_HDR_API},
    {"FILE_TYPE_FILE",     "0",  CW_HDR_API},
    {"FILE_TYPE_DIR",      "1",  CW_HDR_API},
    {"FILE_TYPE_UNKNOWN",  "-1", CW_HDR_API},
};
#define N_BUILTIN_CONSTS ((int)(sizeof(builtin_consts) / sizeof(builtin_consts[0])))

static const char *builtin_const(const char *name) {
    if (!cw_hdr_consts) return NULL;
    for (int i = 0; i < N_BUILTIN_CONSTS; i++)
        if ((builtin_consts[i].hdr & cw_hdr_consts) && builtin_consts[i].name[0] == name[0] &&
            strcmp(builtin_consts[i].name, name) == 0)
            return builtin_consts[i].text;
    return NULL;
}

/* What #ifdef and defined() ask. */
int cw_macro_defined(const char *name) {
    return cw_lex_is_predefined(name) || find_sym_kind(name, SYM_DEFINE) != NULL ||
           builtin_const(name) != NULL;
}

static int tok_set_int(int v) {
    tok_i64 = (int64_t)v;
    tok_ival = v;
    tok_int_is_64 = 0;
    tok_int_unsigned = 0;
    cw_tok_int_has_u = 0;
    return TOK_INT_LIT;
}

/* Longest string literal (after concatenation). */
#define CW_MAX_STRLIT (TOK_SVAL_MAX - 3)

static int tok_set_str(const char *s) {
    int n = (int)strlen(s);
    if (n > CW_MAX_STRLIT) n = CW_MAX_STRLIT;
    if (!pp_mode) {             /* a #if has no use for the text */
        memcpy(tok_sval, s, (size_t)n);
        tok_sval[n] = 0;
    }
    tok_slen = n;
    return TOK_STR_LIT;
}

/* tok_sval holds a name that starts with two underscores. */
static int emit_predefined_macro_token(void) {
    const char *n = tok_sval;
    if (strcmp(n, "__LINE__") == 0) return tok_set_int(line_num);
    if (strcmp(n, "__COUNTER__") == 0) return tok_set_int(predefined_counter++);
    if (strcmp(n, "__STDC__") == 0) return tok_set_int(1);
    if (strcmp(n, "__STDC_VERSION__") == 0) return tok_set_int(199901);
    if (strcmp(n, "__STDC_HOSTED__") == 0) return tok_set_int(0);
    if (strcmp(n, "__C2WASM__") == 0) return tok_set_int(1);
    if (strcmp(n, "__FILE__") == 0) return tok_set_str(src_file ? src_file : "<input>");
    if (strcmp(n, "__DATE__") == 0) return tok_set_str(predefined_date);
    if (strcmp(n, "__TIME__") == 0) return tok_set_str(predefined_time);
    return 0;
}

/* ---- Characters ----------------------------------------------------------
 *
 * A backslash at the very end of a line joins the next line to it (C11
 * 5.1.1.2 phase 2), wherever it is: in the middle of an expression, a
 * string, a // comment or a directive. ch() / advance() / peek_ch() never
 * show such a pair, so nothing above them has to know. */

static int splice_len(int p) {
    if (p + 1 < src_len && source[p] == '\\') {
        if (source[p + 1] == '\n') return 2;
        if (source[p + 1] == '\r' && p + 2 < src_len && source[p + 2] == '\n') return 3;
    }
    return 0;
}

static int ch(void) {
    if (src_pos < src_len && source[src_pos] == '\\') {
        int n;
        while ((n = splice_len(src_pos)) != 0) { src_pos += n; line_num++; }
    }
    if (src_pos >= src_len) return -1;
    return (unsigned char)source[src_pos];
}

static int advance(void) {
    int c = ch();
    if (c < 0) return -1;
    src_pos++;
    if (c == '\n') line_num++;
    return c;
}

/* The character after ch(). */
static int peek_ch(void) {
    if (ch() < 0) return -1;
    int p = src_pos + 1, n;
    while ((n = splice_len(p)) != 0) p += n;
    if (p >= src_len) return -1;
    return (unsigned char)source[p];
}

/* For the directive parser in preproc.c. */
int cw_lex_ch(void) { return ch(); }
int cw_lex_advance(void) { return advance(); }
int cw_lex_peek(void) { return peek_ch(); }

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

/* At the opening of a block comment. It may run over several lines. */
static void skip_block_comment(void) {
    int start = line_num;
    advance(); advance();
    for (;;) {
        int c = ch();
        if (c < 0) {
            int here = line_num;
            line_num = start;       /* say where it starts, not where the file ends */
            error_at("unterminated block comment");
            line_num = here;
            return;
        }
        if (c == '*' && peek_ch() == '/') { advance(); advance(); return; }
        advance();
    }
}

static int in_floor(void) { return pp_mode ? pp_base_sp : 0; }

static void skip_ws(void) {
    for (;;) {
        int c = ch();
        if (c < 0) {
            if (in_sp <= in_floor()) return;
            input_pop(1);           /* this include or macro is finished */
            continue;
        }
        if (c == '\n') {
            if (pp_mode && in_sp == pp_base_sp) return;     /* the directive ends here */
            advance();
            if (!input_in_macro()) at_bol = 1;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { advance(); continue; }
        if (c == '/') {
            int n = peek_ch();
            if (n == '/') {
                while ((c = ch()) >= 0 && c != '\n') advance();
                continue;
            }
            if (n == '*') { skip_block_comment(); continue; }
        }
        return;
    }
}

/* Pass over the rest of a line that is not compiled (a false #if group, or
 * what follows an error). Comments are still comments there -- a block
 * comment may hide an #endif on a later line -- except inside a quoted
 * string, which ends with the line at the latest. */
static void skip_dead_line(void) {
    int q = 0;
    for (;;) {
        int c = ch();
        if (c < 0 || c == '\n') return;
        if (q) {
            advance();
            if (c == '\\' && ch() >= 0 && ch() != '\n') advance();
            else if (c == q) q = 0;
            continue;
        }
        if (c == '"' || c == '\'') { q = c; advance(); continue; }
        if (c == '/') {
            int n = peek_ch();
            if (n == '/') {
                while ((c = ch()) >= 0 && c != '\n') advance();
                return;
            }
            if (n == '*') { skip_block_comment(); continue; }
        }
        advance();
    }
}

/* Move to the first character of the next token: skip blanks and comments,
 * leave inputs that are finished, carry out directives and pass over false
 * #if groups. Returns 0 at the end of the input (in directive mode: of the
 * directive's line). */
static int lex_to_token(void) {
    for (;;) {
        skip_ws();
        int c = ch();
        if (pp_mode) return c >= 0 && c != '\n';
        if (c < 0) {
            if (!eof_seen) {
                eof_seen = 1;
                cw_pp_file_end(0);  /* an #if still open at the end of the file */
            }
            return 0;
        }
        if (preproc_skipping() && !(c == '#' && at_bol)) {
            at_bol = 0;
            skip_dead_line();
            continue;
        }
        if (c != '#') {
            at_bol = 0;
            return 1;
        }
        if (input_in_macro()) {
            /* '#' in replacement text is never a directive (and # / ## are
             * function-like-macro operators, which are not supported) */
            advance();
            error_at("'#' is not allowed in a macro body");
            continue;
        }
        if (!at_bol) {
            error_at("'#' in the middle of a line (a directive must start its own line)");
            skip_dead_line();
            continue;
        }
        preproc_line();
    }
}

#define is_ident_start cw_is_ident_start
#define is_ident_char  cw_is_ident_char

struct kw { const char *name; int tok; };
static const struct kw keywords[] = {
    {"if",       TOK_IF},
    {"else",     TOK_ELSE},
    {"for",      TOK_FOR},
    {"while",    TOK_WHILE},
    {"do",       TOK_DO},
    {"switch",   TOK_SWITCH},
    {"case",     TOK_CASE},
    {"default",  TOK_DEFAULT},
    {"break",    TOK_BREAK},
    {"continue", TOK_CONTINUE},
    {"return",   TOK_RETURN},
    {"int",      TOK_INT},
    {"float",    TOK_FLOAT},
    {"double",   TOK_DOUBLE},
    {"void",     TOK_VOID},
    {"char",     TOK_CHAR},
    {"static",   TOK_STATIC},
    {"const",    TOK_CONST},
    {"unsigned", TOK_UNSIGNED},
    {"long",     TOK_LONG},
    {"short",    TOK_SHORT},
    {"signed",   TOK_SIGNED},
    {"_Bool",    TOK_BOOL},
    {"bool",     TOK_BOOL},
    {"int8_t",   TOK_INT8},
    {"uint8_t",  TOK_UINT8},
    {"int16_t",  TOK_INT16},
    {"uint16_t", TOK_UINT16},
    {"int32_t",  TOK_INT32},
    {"uint32_t", TOK_UINT32},
    {"int64_t",  TOK_INT64},
    {"uint64_t", TOK_UINT64},
    {"size_t",   TOK_SIZE_T},
    {"sizeof",   TOK_SIZEOF},
    {"struct",   TOK_STRUCT},
    /* accepted and ignored: they change nothing in this compiler */
    {"inline",   TOK_QUAL},
    {"register", TOK_QUAL},
    {"volatile", TOK_QUAL},
    {"restrict", TOK_QUAL},
    /* recognised so that the error can say what is not supported */
    {"extern",   TOK_EXTERN},
    {"typedef",  TOK_UNSUPPORTED},
    {"enum",     TOK_UNSUPPORTED},
    {"union",    TOK_UNSUPPORTED},
    {"goto",     TOK_UNSUPPORTED},
    {NULL, 0}
};

static int lookup_keyword(const char *name) {
    for (const struct kw *k = keywords; k->name; k++)
        if (strcmp(name, k->name) == 0) return k->tok;
    return -1;
}

static void lex_int_suffix(int *has_u, int *l_count) {
    *has_u = 0;
    *l_count = 0;
    int u_count = 0, bad = 0;
    for (;;) {
        int c = ch();
        if (c == 'u' || c == 'U') {
            if (++u_count > 1) bad = 1;
            *has_u = 1;
        } else if (c == 'l' || c == 'L') {
            if (++(*l_count) > 2) bad = 1;
        } else {
            break;
        }
        advance();
    }
    if (is_ident_char(ch())) {
        /* take the rest with it, so the junk is not lexed as a name */
        bad = 1;
        while (is_ident_char(ch())) advance();
    }
    if (bad) error_at("invalid integer suffix");
}

static void classify_int_literal(unsigned long long uv, int has_u, int l_count, int is_decimal) {
    int is_64 = 0;
    int is_unsigned = 0;

    if (l_count >= 2) {
        is_64 = 1;
        is_unsigned = has_u || uv > (unsigned long long)LLONG_MAX;
    } else if (l_count == 1) {
        if (has_u) {
            if (uv <= UINT_MAX) {
                is_64 = 0;
                is_unsigned = 1;
            } else {
                is_64 = 1;
                is_unsigned = 1;
            }
        } else {
            /* long is 32-bit in this compiler's model */
            if (uv <= INT_MAX) {
                is_64 = 0;
                is_unsigned = 0;
            } else if (!is_decimal && uv <= UINT_MAX) {
                is_64 = 0;
                is_unsigned = 1;
            } else if (uv <= (unsigned long long)LLONG_MAX) {
                is_64 = 1;
                is_unsigned = 0;
            } else {
                is_64 = 1;
                is_unsigned = 1;
            }
        }
    } else if (has_u) {
        if (uv <= UINT_MAX) {
            is_64 = 0;
            is_unsigned = 1;
        } else {
            is_64 = 1;
            is_unsigned = 1;
        }
    } else if (is_decimal) {
        if (uv <= INT_MAX) {
            is_64 = 0;
            is_unsigned = 0;
        } else if (uv <= (unsigned long long)LLONG_MAX) {
            is_64 = 1;
            is_unsigned = 0;
        } else {
            is_64 = 1;
            is_unsigned = 1;
        }
    } else {
        if (uv <= INT_MAX) {
            is_64 = 0;
            is_unsigned = 0;
        } else if (uv <= UINT_MAX) {
            is_64 = 0;
            is_unsigned = 1;
        } else if (uv <= (unsigned long long)LLONG_MAX) {
            is_64 = 1;
            is_unsigned = 0;
        } else {
            is_64 = 1;
            is_unsigned = 1;
        }
    }

    tok_i64 = (int64_t)uv;
    tok_ival = (int32_t)uv;
    tok_int_is_64 = is_64;
    tok_int_unsigned = is_unsigned;
}

/* An escape sequence; the backslash has been consumed. Writes the bytes it
 * stands for to out[] and returns how many: one, except for a universal
 * character name, which becomes its UTF-8 encoding. */
static int parse_escape_sequence(char *out) {
    int c = ch();
    int v;
    out[0] = 0;
    if (c < 0 || c == '\n') {
        error_at("unterminated escape sequence");
        return 0;
    }
    switch (c) {
    case 'n': v = '\n'; break;
    case 't': v = '\t'; break;
    case 'r': v = '\r'; break;
    case 'a': v = '\a'; break;
    case 'b': v = '\b'; break;
    case 'f': v = '\f'; break;
    case 'v': v = '\v'; break;
    case 'e': v = 27; break;        /* ESC: a GNU extension every compiler has */
    case '\\': case '"': case '\'': case '?': v = c; break;
    case 'x': {
        /* as many hex digits as there are (C11 6.4.4.4) */
        unsigned val = 0;
        int nd = 0, big = 0;
        advance();
        while (isxdigit(c = ch())) {
            val = (val << 4) | (unsigned)hexval(c);
            if (val > 0xFF) { big = 1; val &= 0xFF; }
            advance();
            nd++;
        }
        if (!nd) error_at("\\x needs at least one hex digit");
        else if (big) error_at("hex escape sequence out of range (a char holds up to \\xFF)");
        out[0] = (char)val;
        return 1;
    }
    case 'u': case 'U': {
        int want = (c == 'u') ? 4 : 8, nd = 0;
        uint32_t cp = 0;
        advance();
        while (nd < want && isxdigit(c = ch())) {
            cp = (cp << 4) | (uint32_t)hexval(c);
            advance();
            nd++;
        }
        if (nd != want) {
            error_fmt("\\%c needs %d hex digits", want == 4 ? 'u' : 'U', want);
            out[0] = '?';
            return 1;
        }
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            error_at("invalid universal character name");
            out[0] = '?';
            return 1;
        }
        if (cp < 0x80) { out[0] = (char)cp; return 1; }
        if (cp < 0x800) {
            out[0] = (char)(0xC0 | (cp >> 6));
            out[1] = (char)(0x80 | (cp & 0x3F));
            return 2;
        }
        if (cp < 0x10000) {
            out[0] = (char)(0xE0 | (cp >> 12));
            out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[2] = (char)(0x80 | (cp & 0x3F));
            return 3;
        }
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    default:
        if (c >= '0' && c <= '7') {
            int val = 0, nd = 0;
            while (nd < 3 && (c = ch()) >= '0' && c <= '7') {
                val = (val << 3) + (c - '0');
                advance();
                nd++;
            }
            if (val > 0xFF) {
                error_at("octal escape sequence out of range (a char holds up to \\377)");
                val &= 0xFF;
            }
            out[0] = (char)val;
            return 1;
        }
        /* Not an escape C knows. Like gcc and clang: the character itself,
         * and a warning. */
        advance();
        if (c >= 0x20 && c < 0x7F) warn_fmt("unknown escape sequence '\\%c'", c);
        else warn_fmt("unknown escape sequence (character 0x%02x after the backslash)", c);
        out[0] = (char)c;
        return 1;
    }
    advance();
    out[0] = (char)v;
    return 1;
}

/* Skip a quoted literal whose text is not wanted; its opening quote has
 * been consumed. */
static void skip_quoted(int q) {
    for (;;) {
        int c = ch();
        if (c < 0 || c == '\n') return;
        advance();
        if (c == q) return;
        if (c == '\\' && ch() >= 0 && ch() != '\n') advance();
    }
}

/* One "..." piece of a string literal, appended at tok_sval[*len]. The
 * opening quote has been consumed; the closing one is consumed here. A
 * literal that does not fit is reported once (*fits) and still read to its
 * end, so that its tail is never taken for code. */
static void lex_string_segment(int *len, int *fits) {
    for (;;) {
        char bytes[4];
        int n = 1;
        int c = ch();
        if (c < 0 || c == '\n') {
            error_at("unterminated string literal");
            return;
        }
        advance();
        if (c == '"') return;
        if (c == '\\') n = parse_escape_sequence(bytes);
        else bytes[0] = (char)c;
        if (*len + n > CW_MAX_STRLIT) {
            if (*fits)
                error_fmt("string literal too long (the limit is %d characters)", CW_MAX_STRLIT);
            *fits = 0;
            continue;
        }
        memcpy(tok_sval + *len, bytes, (size_t)n);
        *len += n;
    }
}

static void macro_push(const char *text, const char *name) {
    if (++n_expansions > CW_MAX_MACRO_EXPANSIONS)
        cw_fatal("%s:%d: error: too many macro expansions (limit %d) at '%s'\n",
                 src_file ? src_file : "<input>", line_num, CW_MAX_MACRO_EXPANSIONS, name);
    if (!text[0]) return;       /* an empty macro: nothing to read */
    if (in_sp >= CW_MAX_INPUT_DEPTH)
        cw_fatal("%s:%d: error: macros nested too deeply (limit %d) at '%s'\n",
                 src_file ? src_file : "<input>", line_num, CW_MAX_INPUT_DEPTH, name);
    InputFrame *f = input_push();
    f->macro = (char *)text;
    source = (char *)text;
    src_pos = 0;
    src_len = (int)strlen(text);
}

/* The replacement text of `name` if it is a macro (or built-in constant)
 * that is to be expanded here, else NULL. A macro that is already being
 * expanded is not expanded again inside its own expansion (C11
 * 6.10.3.4p2): it stays a name. */
static const char *macro_text(const char *name) {
    Symbol *mac = find_sym_kind(name, SYM_DEFINE);
    const char *text = mac ? (mac->macro_val ? mac->macro_val : "") : builtin_const(name);
    if (text && text[0] && macro_is_active(text)) return NULL;
    return text;
}

/* The rest of a string literal token whose first piece is tok_sval[0..len):
 * adjacent string literals are one string (C11 5.1.1.2 phase 6), whether
 * the next piece is written out, comes from a macro, or is __FILE__,
 * __DATE__ or __TIME__. */
static CW_NOINLINE int lex_string_tail(int len, int fits) {
    for (;;) {
        if (!lex_to_token()) break;
        int c = ch();
        if (c == '"') {
            advance();
            lex_string_segment(&len, &fits);
            continue;
        }
        if (!is_ident_start(c)) break;

        /* A name: look at it without taking it. If it is a macro, expand
         * it -- what it expands to is the next token either way. */
        char name[CW_MAX_IDENT + 1];
        int save_pos = src_pos, save_line = line_num;
        int n = 0, too_long = 0;
        while (is_ident_char(ch())) {
            int ic = advance();
            if (n < CW_MAX_IDENT) name[n++] = (char)ic;
            else too_long = 1;
        }
        name[n] = 0;
        if (!too_long) {
            const char *piece = NULL;
            if (strcmp(name, "__FILE__") == 0) piece = src_file ? src_file : "<input>";
            else if (strcmp(name, "__DATE__") == 0) piece = predefined_date;
            else if (strcmp(name, "__TIME__") == 0) piece = predefined_time;
            if (piece) {
                int pl = (int)strlen(piece);
                if (len + pl > CW_MAX_STRLIT) {
                    if (fits)
                        error_fmt("string literal too long (the limit is %d characters)", CW_MAX_STRLIT);
                    fits = 0;
                } else {
                    memcpy(tok_sval + len, piece, (size_t)pl);
                    len += pl;
                }
                continue;
            }
            if (!cw_lex_is_predefined(name)) {
                const char *text = macro_text(name);
                if (text) {
                    macro_push(text, name);
                    continue;
                }
            }
        }
        src_pos = save_pos;
        line_num = save_line;
        break;
    }
    tok_sval[len] = 0;
    tok_slen = len;
    return TOK_STR_LIT;
}

/* strtod() reads the decimal point of the process's locale, and the host
 * program may have set one (a Qt application does): hand it the literal
 * with that character, so 3.75 is 3.75 in every locale. */
static CW_NOINLINE void lex_float_value(char *s) {
    char *dot = strchr(s, '.');
    if (dot) {
        struct lconv *lc = localeconv();
        const char *dp = lc ? lc->decimal_point : NULL;
        if (dp && dp[0] && !dp[1]) {
            *dot = dp[0];
        } else if (dp && dp[0]) {
            size_t dl = strlen(dp), head = (size_t)(dot - s);
            char *t = (char *)cw_malloc(strlen(s) + dl + 1);
            memcpy(t, s, head);
            memcpy(t + head, dp, dl);
            strcpy(t + head + dl, dot + 1);
            tok_fval = strtof(t, NULL);
            tok_dval = strtod(t, NULL);
            cw_free(t);
            return;
        }
    }
    tok_fval = strtof(s, NULL);
    tok_dval = strtod(s, NULL);
}

#define CW_MAX_FLOAT_TEXT 127

/* A number; ch() is its first character (a digit, or '.' before a digit). */
static CW_NOINLINE int lex_number(void) {
    unsigned long long uv = 0;
    int overflow = 0, has_u = 0, l_count = 0;
    int c = ch();

    if (c == '0' && (peek_ch() == 'x' || peek_ch() == 'X')) {
        int nd = 0;
        advance(); advance();
        while (isxdigit(c = ch())) {
            if (uv >> 60) overflow = 1;
            uv = (uv << 4) | (unsigned)hexval(c);
            advance();
            nd++;
        }
        if (!nd) error_at("invalid hex literal");
        lex_int_suffix(&has_u, &l_count);
        if (overflow) { error_at("integer literal is too large for any integer type"); uv = 0; }
        classify_int_literal(uv, has_u, l_count, 0);
        cw_tok_int_has_u = has_u;
        return TOK_INT_LIT;
    }

    /* Digits: a decimal or octal integer, or the start of a floating
     * literal -- which it is shows only after them, so both integer values
     * are worked out on the way and the text is kept for strtod. */
    char text[CW_MAX_FLOAT_TEXT + 1];
    int len = 0, too_long = 0, ndig = 0, bad_octal = 0, oct_overflow = 0;
    unsigned long long ov = 0;
    int leading_zero = (c == '0');
#define NUM_PUT(x) do { if (len < CW_MAX_FLOAT_TEXT) text[len++] = (char)(x); else too_long = 1; } while (0)
    while (isdigit(c = ch())) {
        unsigned d = (unsigned)(c - '0');
        if (uv > (ULLONG_MAX - d) / 10) overflow = 1;
        else uv = uv * 10 + d;
        if (d > 7) bad_octal = 1;
        if (ov >> 61) oct_overflow = 1;
        ov = (ov << 3) | (d & 7);
        NUM_PUT(c);
        advance();
        ndig++;
    }
    int is_float = 0;
    if (ch() == '.') {
        int frac = 0;
        is_float = 1;
        NUM_PUT('.');
        advance();
        while (isdigit(c = ch())) { NUM_PUT(c); advance(); frac = 1; }
        if (!frac && ch() == '.') error_at("invalid float literal");
    }
    if (ch() == 'e' || ch() == 'E') {
        int exp_digits = 0;
        is_float = 1;
        NUM_PUT('e');
        advance();
        if (ch() == '+' || ch() == '-') NUM_PUT(advance());
        while (isdigit(c = ch())) { NUM_PUT(c); advance(); exp_digits = 1; }
        if (!exp_digits) error_at("invalid float exponent");
    }
#undef NUM_PUT
    if (is_float) {
        int has_f = 0;
        if (ch() == 'f' || ch() == 'F') { advance(); has_f = 1; }
        else if (ch() == 'l' || ch() == 'L') advance();    /* long double is double */
        if (is_ident_char(ch())) {
            while (is_ident_char(ch())) advance();
            error_at("invalid float suffix");
        }
        if (too_long) {
            error_fmt("floating-point literal too long (the limit is %d characters)", CW_MAX_FLOAT_TEXT);
            len = 1;            /* its first digit */
        }
        text[len] = 0;
        lex_float_value(text);
        tok_i64 = 0;
        tok_int_is_64 = 0;
        tok_int_unsigned = 0;
        return has_f ? TOK_FLOAT_LIT : TOK_DOUBLE_LIT;
    }

    int is_octal = leading_zero && ndig > 1;
    if (is_octal) {
        if (bad_octal) error_at("invalid octal literal");
        uv = ov;
        overflow = oct_overflow;
    }
    lex_int_suffix(&has_u, &l_count);
    if (overflow) { error_at("integer literal is too large for any integer type"); uv = 0; }
    classify_int_literal(uv, has_u, l_count, !is_octal);
    cw_tok_int_has_u = has_u;
    return TOK_INT_LIT;
}

/* A character literal; ch() is the opening quote. Its value is that of the
 * char converted to int, and char is signed: '\xff' is -1, and equal to a
 * char that holds 0xFF. */
static int lex_char(void) {
    int value = 0;
    advance();
    int c = ch();
    if (c == '\'') {
        advance();
        error_at("empty character literal");
    } else if (c < 0 || c == '\n') {
        error_at("unterminated character literal");
    } else {
        if (c == '\\') {
            char b[4];
            advance();
            if (parse_escape_sequence(b) > 1)
                error_at("character too large for a character literal (UTF-8 text needs a string)");
            value = (int)(int8_t)(uint8_t)b[0];
        } else {
            advance();
            value = (int)(int8_t)(uint8_t)c;
        }
        if (ch() == '\'') {
            advance();
        } else if (ch() < 0 || ch() == '\n') {
            error_at("unterminated character literal");
        } else {
            skip_quoted('\'');
            error_at("multi-character character literal not supported");
        }
    }
    tok_ival = value;
    tok_i64 = (int64_t)value;
    tok_int_is_64 = 0;
    tok_int_unsigned = 0;
    cw_tok_int_has_u = 0;
    return TOK_CHAR_LIT;
}

/* `defined NAME` / `defined(NAME)` in a #if: the name is not expanded. */
static int lex_defined(void) {
    int paren = 0, n = 0;
    skip_ws();
    if (ch() == '(') { advance(); paren = 1; skip_ws(); }
    if (!is_ident_start(ch())) {
        error_at("expected a macro name after 'defined'");
        return tok_set_int(0);
    }
    while (is_ident_char(ch())) {
        int ic = advance();
        if (n < CW_MAX_IDENT) tok_sval[n++] = (char)ic;
    }
    tok_sval[n] = 0;
    if (paren) {
        skip_ws();
        if (ch() == ')') advance();
        else error_at("expected ')' after defined(name");
    }
    return tok_set_int(cw_macro_defined(tok_sval));
}

/* Can a token start with this character? */
static int is_token_start(int c) {
    return c < 0 || is_ident_char(c) || isspace(c) || (c > 0x20 && c < 0x7F && c != '@' && c != '$' && c != '`' && c != '\\');
}

static int lex_raw(void) {
restart:
    if (!lex_to_token()) return TOK_EOF;
    tok_int_is_64 = 0;
    tok_int_unsigned = 0;
    tok_i64 = 0;
    cw_tok_int_has_u = 0;

    int c = ch();

    /* Identifiers, macros and keywords. Macros come first: a program may
     * #define a keyword. */
    if (is_ident_start(c)) {
        int len = 0;
        int total = 0;
        while (is_ident_char(ch())) {
            int ic = advance();
            if (len < CW_MAX_IDENT) tok_sval[len++] = (char)ic;
            total++;
        }
        tok_sval[len] = 0;
        if (total > CW_MAX_IDENT)
            error_fmt("identifier too long (%d characters, the limit is %d): %s...",
                      total, CW_MAX_IDENT, tok_sval);

        if (pp_mode && strcmp(tok_sval, "defined") == 0) return lex_defined();

        if (tok_sval[0] == '_' && tok_sval[1] == '_') {
            int predef = emit_predefined_macro_token();
            if (predef == TOK_STR_LIT && !pp_mode) return lex_string_tail(tok_slen, 1);
            if (predef) return predef;
        }

        const char *text = macro_text(tok_sval);
        if (text) {
            macro_push(text, tok_sval);     /* read the replacement text next */
            goto restart;
        }
        if (!pp_mode) {         /* in a #if a keyword is a name like any other */
            int kw = lookup_keyword(tok_sval);
            if (kw >= 0) return kw;
        }
        return TOK_NAME;
    }

    if (isdigit(c) || (c == '.' && isdigit(peek_ch()))) return lex_number();

    if (c == '"') {
        int len = 0, fits = 1;
        advance();
        if (pp_mode) { skip_quoted('"'); return TOK_STR_LIT; }
        lex_string_segment(&len, &fits);
        return lex_string_tail(len, fits);
    }

    if (c == '\'') return lex_char();

    /* Punctuation and operators */
    advance();
    switch (c) {
    case '(': return TOK_LPAREN;
    case ')': return TOK_RPAREN;
    case '{': return TOK_LBRACE;
    case '}': return TOK_RBRACE;
    case '[': return TOK_LBRACKET;
    case ']': return TOK_RBRACKET;
    case ';': return TOK_SEMI;
    case ',': return TOK_COMMA;
    case '.': return TOK_DOT;
    case '~': return TOK_TILDE;
    case '?': return TOK_QUESTION;
    case ':': return TOK_COLON;

    case '+':
        if (ch() == '+') { advance(); return TOK_INC; }
        if (ch() == '=') { advance(); return TOK_PLUS_EQ; }
        return TOK_PLUS;
    case '-':
        if (ch() == '-') { advance(); return TOK_DEC; }
        if (ch() == '=') { advance(); return TOK_MINUS_EQ; }
        if (ch() == '>') { advance(); return TOK_ARROW; }
        return TOK_MINUS;
    case '*':
        if (ch() == '=') { advance(); return TOK_STAR_EQ; }
        return TOK_STAR;
    case '/':
        if (ch() == '=') { advance(); return TOK_SLASH_EQ; }
        return TOK_SLASH;
    case '%':
        if (ch() == '=') { advance(); return TOK_PERCENT_EQ; }
        return TOK_PERCENT;
    case '&':
        if (ch() == '&') { advance(); return TOK_AND_AND; }
        if (ch() == '=') { advance(); return TOK_AMP_EQ; }
        return TOK_AMP;
    case '|':
        if (ch() == '|') { advance(); return TOK_OR_OR; }
        if (ch() == '=') { advance(); return TOK_PIPE_EQ; }
        return TOK_PIPE;
    case '^':
        if (ch() == '=') { advance(); return TOK_CARET_EQ; }
        return TOK_CARET;
    case '!':
        if (ch() == '=') { advance(); return TOK_NE; }
        return TOK_BANG;
    case '<':
        if (ch() == '<') { advance(); if (ch() == '=') { advance(); return TOK_LSHIFT_EQ; } return TOK_LSHIFT; }
        if (ch() == '=') { advance(); return TOK_LE; }
        return TOK_LT;
    case '>':
        if (ch() == '>') { advance(); if (ch() == '=') { advance(); return TOK_RSHIFT_EQ; } return TOK_RSHIFT; }
        if (ch() == '=') { advance(); return TOK_GE; }
        return TOK_GT;
    case '=':
        if (ch() == '=') { advance(); return TOK_EQ; }
        return TOK_ASSIGN;
    }

    /* Not a character C uses outside a literal. In a #if the evaluator
     * reports it; elsewhere report it once and drop the junk around it. */
    if (pp_mode) return TOK_PP_DONE;
    if (c == '\\') error_at("stray '\\' (a line continuation must be the last character of its line)");
    else if (c > 0x20 && c < 0x7F) error_fmt("unexpected character '%c'", c);
    else error_fmt("unexpected character (0x%02x)", c);
    while (!is_token_start(ch())) advance();
    goto restart;
}

int next_token(void) {
    /* write the new token's text into the other buffer */
    tok_sval = (tok_sval == sval_buf_a) ? sval_buf_b : sval_buf_a;
    tok = lex_raw();
    return tok;
}

/* ---- The tokens of a #if / #elif line (for preproc.c) -------------------
 *
 * Between begin and end, cw_lex_pp_token() returns the line's tokens, with
 * macros expanded as in ordinary code, `defined` evaluated, and TOK_EOF at
 * the end of the line. The parser's own token is not touched: the caller
 * is the lexer on its way to it. */
void cw_lex_pp_begin(void) {
    pp_mode = 1;
    pp_base_sp = in_sp;
    pp_saved_sval = tok_sval;
    tok_sval = pp_sval;
}

int cw_lex_pp_token(void) {
    return lex_raw();
}

void cw_lex_pp_end(void) {
    /* an error may have stopped the evaluation inside a macro */
    while (in_sp > pp_base_sp) input_pop(0);
    tok_sval = pp_saved_sval;
    pp_mode = 0;
}

/* Is the current token, a name, followed by ':'? Only a label is, at the
 * start of a statement. (A plain look at the text: enough to give goto and
 * labels a proper message.) */
int cw_lex_peek_colon(void) {
    int p = src_pos;
    while (p < src_len && (source[p] == ' ' || source[p] == '\t' || source[p] == '\r' || source[p] == '\n')) p++;
    return p < src_len && source[p] == ':';
}

void expect(int t) {
    if (tok != t) {
        error_fmt("expected %s, got %s", tok_name(t), tok_name(tok));
        return;
    }
    next_token();
}

int accept(int t) {
    if (tok == t) { next_token(); return 1; }
    return 0;
}

/* ---- Error recovery: skip to synchronization point ---- */
void synchronize(int stop_at_semi, int stop_at_brace, int stop_at_rparen) {
    while (tok != TOK_EOF) {
        if (stop_at_semi && tok == TOK_SEMI) {
            next_token();  /* Consume the semicolon */
            break;
        }
        if (stop_at_brace && tok == TOK_RBRACE) {
            break;  /* Don't consume - let caller handle it */
        }
        if (stop_at_rparen && tok == TOK_RPAREN) {
            break;  /* Don't consume - let caller handle it */
        }
        next_token();
    }
}

const char *tok_name(int t) {
    static const char *const names[] = {
        [TOK_EOF] = "end-of-file", [TOK_NAME] = "identifier", [TOK_INT_LIT] = "integer literal",
        [TOK_FLOAT_LIT] = "float literal", [TOK_DOUBLE_LIT] = "double literal",
        [TOK_STR_LIT] = "string literal", [TOK_CHAR_LIT] = "char literal",
        [TOK_LPAREN] = "'('", [TOK_RPAREN] = "')'", [TOK_LBRACE] = "'{'", [TOK_RBRACE] = "'}'",
        [TOK_LBRACKET] = "'['", [TOK_RBRACKET] = "']'", [TOK_SEMI] = "';'", [TOK_COMMA] = "','",
        [TOK_DOT] = "'.'", [TOK_ARROW] = "'->'",
        [TOK_PLUS] = "'+'", [TOK_MINUS] = "'-'", [TOK_STAR] = "'*'", [TOK_SLASH] = "'/'",
        [TOK_PERCENT] = "'%'", [TOK_AMP] = "'&'", [TOK_PIPE] = "'|'", [TOK_CARET] = "'^'",
        [TOK_TILDE] = "'~'", [TOK_BANG] = "'!'", [TOK_LT] = "'<'", [TOK_GT] = "'>'",
        [TOK_LSHIFT] = "'<<'", [TOK_RSHIFT] = "'>>'", [TOK_EQ] = "'=='", [TOK_NE] = "'!='",
        [TOK_LE] = "'<='", [TOK_GE] = "'>='", [TOK_AND_AND] = "'&&'", [TOK_OR_OR] = "'||'",
        [TOK_ASSIGN] = "'='", [TOK_PLUS_EQ] = "'+='", [TOK_MINUS_EQ] = "'-='",
        [TOK_STAR_EQ] = "'*='", [TOK_SLASH_EQ] = "'/='", [TOK_PERCENT_EQ] = "'%='",
        [TOK_AMP_EQ] = "'&='", [TOK_PIPE_EQ] = "'|='", [TOK_CARET_EQ] = "'^='",
        [TOK_LSHIFT_EQ] = "'<<='", [TOK_RSHIFT_EQ] = "'>>='", [TOK_INC] = "'++'", [TOK_DEC] = "'--'",
        [TOK_QUESTION] = "'?'", [TOK_COLON] = "':'",
        [TOK_IF] = "'if'", [TOK_ELSE] = "'else'", [TOK_FOR] = "'for'", [TOK_WHILE] = "'while'",
        [TOK_DO] = "'do'", [TOK_SWITCH] = "'switch'", [TOK_CASE] = "'case'",
        [TOK_DEFAULT] = "'default'", [TOK_BREAK] = "'break'", [TOK_CONTINUE] = "'continue'",
        [TOK_RETURN] = "'return'", [TOK_INT] = "'int'", [TOK_FLOAT] = "'float'",
        [TOK_DOUBLE] = "'double'", [TOK_VOID] = "'void'", [TOK_CHAR] = "'char'",
        [TOK_STATIC] = "'static'", [TOK_CONST] = "'const'", [TOK_UNSIGNED] = "'unsigned'",
        [TOK_LONG] = "'long'", [TOK_SHORT] = "'short'", [TOK_SIGNED] = "'signed'",
        [TOK_BOOL] = "'bool'", [TOK_STRUCT] = "'struct'", [TOK_INT8] = "'int8_t'",
        [TOK_INT16] = "'int16_t'", [TOK_INT32] = "'int32_t'", [TOK_INT64] = "'int64_t'",
        [TOK_SIZE_T] = "'size_t'", [TOK_UINT8] = "'uint8_t'", [TOK_UINT16] = "'uint16_t'",
        [TOK_UINT32] = "'uint32_t'", [TOK_UINT64] = "'uint64_t'", [TOK_SIZEOF] = "'sizeof'",
        [TOK_QUAL] = "a type qualifier", [TOK_EXTERN] = "'extern'",
        [TOK_UNSUPPORTED] = "an unsupported keyword",
    };
    if (t >= 0 && t < (int)(sizeof(names) / sizeof(names[0])) && names[t]) return names[t];
    return "<token>";
}
