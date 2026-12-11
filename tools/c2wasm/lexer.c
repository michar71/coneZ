/*
 * lexer.c — C tokenizer for c2wasm
 */
#include "c2wasm.h"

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
} InputFrame;

static InputFrame in_stk[CW_MAX_INPUT_DEPTH];
static int in_sp;
static int n_includes;      /* include frames on the stack */
static int n_expansions;    /* macro expansions so far in this compile */

static void input_pop(void) {
    InputFrame *f = &in_stk[--in_sp];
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

/* Leave every input that has been read to its end. */
static void input_pop_done(void) {
    while (in_sp > 0 && src_pos >= src_len) input_pop();
}

static int input_in_macro(void) {
    return in_sp > 0 && in_stk[in_sp - 1].macro != NULL;
}

static int macro_is_active(const Symbol *mac) {
    for (int i = 0; i < in_sp; i++)
        if (in_stk[i].macro && in_stk[i].macro == mac->macro_val) return 1;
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
    return 1;
}

static char *addr_names;      /* NUL-separated list (see cw_scan_addr_taken) */
static int addr_names_len, addr_names_cap;

/* Back to the outermost text (the source file), freeing included files. */
void lex_reset(void) {
    while (in_sp > 0) {
        /* an error may have stopped the compile mid-include: do not let
         * input_pop() resurrect a file name that is about to be freed */
        input_pop();
    }
    n_includes = 0;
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

static int emit_predefined_macro_token(void) {
    if (strcmp(tok_sval, "__LINE__") == 0) {
        tok_i64 = (int64_t)line_num;
        tok_ival = line_num;
        tok_int_is_64 = 0;
        tok_int_unsigned = 0;
        return TOK_INT_LIT;
    }
    if (strcmp(tok_sval, "__COUNTER__") == 0) {
        tok_i64 = (int64_t)predefined_counter;
        tok_ival = predefined_counter;
        tok_int_is_64 = 0;
        tok_int_unsigned = 0;
        predefined_counter++;
        return TOK_INT_LIT;
    }
    if (strcmp(tok_sval, "__STDC__") == 0) {
        tok_i64 = 1;
        tok_ival = 1;
        tok_int_is_64 = 0;
        tok_int_unsigned = 0;
        return TOK_INT_LIT;
    }
    if (strcmp(tok_sval, "__STDC_VERSION__") == 0) {
        tok_i64 = 199901;
        tok_ival = 199901;
        tok_int_is_64 = 0;
        tok_int_unsigned = 0;
        return TOK_INT_LIT;
    }
    if (strcmp(tok_sval, "__STDC_HOSTED__") == 0) {
        tok_i64 = 0;
        tok_ival = 0;
        tok_int_is_64 = 0;
        tok_int_unsigned = 0;
        return TOK_INT_LIT;
    }
    if (strcmp(tok_sval, "__FILE__") == 0) {
        const char *f = src_file ? src_file : "<input>";
        tok_slen = (int)strlen(f);
        if (tok_slen > TOK_SVAL_MAX - 1)
            tok_slen = TOK_SVAL_MAX - 1;
        memcpy(tok_sval, f, tok_slen);
        tok_sval[tok_slen] = 0;
        return TOK_STR_LIT;
    }
    if (strcmp(tok_sval, "__DATE__") == 0) {
        tok_slen = (int)strlen(predefined_date);
        memcpy(tok_sval, predefined_date, tok_slen + 1);
        return TOK_STR_LIT;
    }
    if (strcmp(tok_sval, "__TIME__") == 0) {
        tok_slen = (int)strlen(predefined_time);
        memcpy(tok_sval, predefined_time, tok_slen + 1);
        return TOK_STR_LIT;
    }
    return 0;
}

static int ch(void) {
    if (src_pos >= src_len) return -1;
    return (unsigned char)source[src_pos];
}

static int advance(void) {
    if (src_pos >= src_len) return -1;
    int c = (unsigned char)source[src_pos++];
    if (c == '\n') line_num++;
    return c;
}

static int peek_ch(void) {
    if (src_pos + 1 >= src_len) return -1;
    return (unsigned char)source[src_pos + 1];
}

static void skip_ws(void) {
    for (;;) {
        input_pop_done();
        if (src_pos >= src_len) break;
        int c = ch();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { advance(); continue; }
        /* // comment */
        if (c == '/' && peek_ch() == '/') {
            advance(); advance();
            while (src_pos < src_len && ch() != '\n') advance();
            continue;
        }
        /* block comment */
        if (c == '/' && peek_ch() == '*') {
            advance(); advance();
            int found = 0;
            while (src_pos < src_len) {
                if (ch() == '*' && peek_ch() == '/') { advance(); advance(); found = 1; break; }
                advance();
            }
            if (!found) error_at("unterminated block comment");
            continue;
        }
        break;
    }
}

#define is_ident_start cw_is_ident_start
#define is_ident_char  cw_is_ident_char

struct kw { const char *name; int tok; };
static struct kw keywords[] = {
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
    {NULL, 0}
};

static int lookup_keyword(const char *name) {
    for (struct kw *k = keywords; k->name; k++)
        if (strcmp(name, k->name) == 0) return k->tok;
    return -1;
}

static void lex_int_suffix(int *has_u, int *l_count) {
    *has_u = 0;
    *l_count = 0;
    int u_count = 0;
    while (src_pos < src_len && (ch() == 'u' || ch() == 'U' || ch() == 'l' || ch() == 'L')) {
        if (ch() == 'u' || ch() == 'U') {
            u_count++;
            if (u_count > 1)
                error_at("invalid integer suffix");
            *has_u = 1;
        } else {
            (*l_count)++;
            if (*l_count > 2)
                error_at("invalid integer suffix");
        }
        advance();
    }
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

static int parse_escape_sequence(void) {
    if (src_pos >= src_len || ch() == '\n')
        error_at("unterminated escape sequence");

    int c = ch();
    switch (c) {
    case 'n': advance(); return '\n';
    case 't': advance(); return '\t';
    case 'r': advance(); return '\r';
    case 'a': advance(); return '\a';
    case 'b': advance(); return '\b';
    case 'f': advance(); return '\f';
    case 'v': advance(); return '\v';
    case '\\': advance(); return '\\';
    case '"': advance(); return '"';
    case '\'': advance(); return '\'';
    case '?': advance(); return '?';
    case 'x': {
        advance();
        int val = 0;
        int hex_digits = 0;
        while (src_pos < src_len && isxdigit(ch()) && hex_digits < 2) {
            int d = ch();
            if (d >= '0' && d <= '9') val = val * 16 + d - '0';
            else if (d >= 'a' && d <= 'f') val = val * 16 + d - 'a' + 10;
            else val = val * 16 + d - 'A' + 10;
            advance();
            hex_digits++;
        }
        if (!hex_digits)
            error_at("invalid hex escape sequence");
        return val;
    }
    default:
        if (c >= '0' && c <= '7') {
            int val = 0;
            int oct_digits = 0;
            while (src_pos < src_len && ch() >= '0' && ch() <= '7' && oct_digits < 3) {
                val = (val << 3) + (ch() - '0');
                advance();
                oct_digits++;
            }
            return val;
        }
        advance();
        return c;
    }
}

/* Append one "..." segment (the opening quote is consumed, the closing one
 * is not). Returns 0 when the literal does not fit in the token buffer. */
static int append_string_segment(int *len, int max_len) {
    while (src_pos < src_len && ch() != '"' && ch() != '\n') {
        if (*len >= max_len - 1) return 0;
        if (ch() == '\\') {
            advance();
            tok_sval[(*len)++] = (char)parse_escape_sequence();
        } else {
            tok_sval[(*len)++] = advance();
        }
    }
    return 1;
}

/* After "too long": skip the rest of the segment and its closing quote, so
 * the tail of the literal is not parsed as code. */
static void skip_string_rest(void) {
    while (src_pos < src_len && ch() != '"' && ch() != '\n') {
        if (ch() == '\\') advance();
        if (src_pos < src_len && ch() != '\n') advance();
    }
    if (src_pos < src_len && ch() == '"') advance();
}

static int lex_raw(void) {
restart:
    tok_int_is_64 = 0;
    tok_int_unsigned = 0;
    tok_i64 = 0;

    skip_ws();
    if (src_pos >= src_len) return TOK_EOF;

    /* When inside #if 0 / #ifdef skip, only process # directives */
    while (preproc_skipping() && ch() != '#' && src_pos < src_len) {
        /* Skip to end of line */
        while (src_pos < src_len && ch() != '\n') advance();
        skip_ws();
        if (src_pos >= src_len) return TOK_EOF;
    }

    /* Preprocessor directive */
    if (ch() == '#') {
        if (input_in_macro()) {
            /* '#' in replacement text is never a directive (and # / ## are
             * function-like-macro operators, which are not supported) */
            advance();
            error_at("'#' is not allowed in a macro body");
            goto restart;
        }
        if (preproc_line()) return TOK_PP_DONE;
        /* If preproc didn't consume, treat # as unexpected */
        advance();
        error_at("unexpected '#'");
        return TOK_PP_DONE;
    }

    int c = ch();

    /* Identifiers and keywords */
    if (is_ident_start(c)) {
        int len = 0;
        int total = 0;
        while (src_pos < src_len && is_ident_char(ch())) {
            int ic = advance();
            if (len < CW_MAX_IDENT) tok_sval[len++] = (char)ic;
            total++;
        }
        tok_sval[len] = 0;
        if (total > CW_MAX_IDENT)
            error_fmt("identifier too long (%d characters, the limit is %d): %s...",
                      total, CW_MAX_IDENT, tok_sval);

        int kw = lookup_keyword(tok_sval);
        if (kw >= 0) return kw;

        int predef = emit_predefined_macro_token();
        if (predef) return predef;

        /* Macro expansion: read the replacement text next. A macro that is
         * already being expanded stays an identifier. */
        Symbol *mac = find_sym_kind(tok_sval, SYM_DEFINE);
        if (mac && !macro_is_active(mac)) {
            if (++n_expansions > CW_MAX_MACRO_EXPANSIONS)
                cw_fatal("%s:%d: error: too many macro expansions (at '%s')\n",
                         src_file ? src_file : "<input>", line_num, tok_sval);
            if (HAS_MACRO_VAL(mac)) {
                if (in_sp >= CW_MAX_INPUT_DEPTH)
                    cw_fatal("%s:%d: error: macros nested too deeply (at '%s')\n",
                             src_file ? src_file : "<input>", line_num, tok_sval);
                InputFrame *f = input_push();
                f->macro = mac->macro_val;
                source = mac->macro_val;
                src_pos = 0;
                src_len = (int)strlen(mac->macro_val);
            }
            goto restart;   /* empty macro: just continue with what follows */
        }

        return TOK_NAME;
    }

    /* Numeric literals */
    if (isdigit(c) || (c == '.' && isdigit(peek_ch()))) {
        char nbuf[128];
        int len = 0;
        int is_float = 0;

        if (c == '0' && (peek_ch() == 'x' || peek_ch() == 'X')) {
            /* Hex */
            nbuf[len++] = advance(); nbuf[len++] = advance();
            int has_hex_digit = 0;
            while (src_pos < src_len && isxdigit(ch()) && len < 62) {
                nbuf[len++] = advance();
                has_hex_digit = 1;
            }
            nbuf[len] = 0;

            if (!has_hex_digit)
                error_at("invalid hex literal");

            /* Optional U/L suffixes */
            int has_u = 0, l_count = 0;
            lex_int_suffix(&has_u, &l_count);
            if (is_ident_start(ch()))
                error_at("invalid integer suffix");

            unsigned long long uv = strtoull(nbuf, NULL, 16);
            classify_int_literal(uv, has_u, l_count, 0);
            return TOK_INT_LIT;
        }

        if (c == '0' && isdigit(peek_ch())) {
            /* Octal integer (reject 8/9 digits) */
            int bad_octal = 0;
            nbuf[len++] = advance(); /* leading 0 */
            while (src_pos < src_len && isdigit(ch()) && len < 62) {
                if (ch() > '7') bad_octal = 1;
                nbuf[len++] = advance();
            }
            nbuf[len] = 0;

            if (bad_octal)
                error_at("invalid octal literal");

            int has_u = 0, l_count = 0;
            lex_int_suffix(&has_u, &l_count);
            if (is_ident_start(ch()))
                error_at("invalid integer suffix");

            unsigned long long uv = strtoull(nbuf, NULL, 8);
            classify_int_literal(uv, has_u, l_count, 0);
            return TOK_INT_LIT;
        }

        /* Decimal or float */
        while (src_pos < src_len && isdigit(ch()) && len < 62)
            nbuf[len++] = advance();
        if (src_pos < src_len && ch() == '.') {
            is_float = 1;
            nbuf[len++] = advance();
            int frac_digits = 0;
            while (src_pos < src_len && isdigit(ch()) && len < 62) {
                nbuf[len++] = advance();
                frac_digits = 1;
            }
            if (!frac_digits && ch() == '.')
                error_at("invalid float literal");
        }
        if (src_pos < src_len && (ch() == 'e' || ch() == 'E')) {
            is_float = 1;
            nbuf[len++] = advance();
            if (src_pos < src_len && (ch() == '+' || ch() == '-'))
                nbuf[len++] = advance();
            int exp_digits = 0;
            while (src_pos < src_len && isdigit(ch()) && len < 62) {
                nbuf[len++] = advance();
                exp_digits = 1;
            }
            if (!exp_digits)
                error_at("invalid float exponent");
        }
        nbuf[len] = 0;

        /* Check for f/F suffix — explicit float vs implicit double */
        int has_f_suffix = 0;
        if (is_float && src_pos < src_len && (ch() == 'f' || ch() == 'F')) {
            advance();
            is_float = 1;
            has_f_suffix = 1;
        }
        if (is_float && is_ident_start(ch()))
            error_at("invalid float suffix");

        if (is_float) {
            tok_fval = strtof(nbuf, NULL);
            tok_dval = strtod(nbuf, NULL);
            tok_i64 = 0;
            tok_int_is_64 = 0;
            tok_int_unsigned = 0;
            return has_f_suffix ? TOK_FLOAT_LIT : TOK_DOUBLE_LIT;
        }
        int has_u = 0, l_count = 0;
        lex_int_suffix(&has_u, &l_count);
        if (is_ident_start(ch()))
            error_at("invalid integer suffix");
        unsigned long long uv = strtoull(nbuf, NULL, 10);
        classify_int_literal(uv, has_u, l_count, 1);
        return TOK_INT_LIT;
    }

    /* String literal */
    if (c == '"') {
        advance();
        int len = 0;
        const int MAX_STRLEN = TOK_SVAL_MAX - 2; /* Reserve 1 for null, 1 for safety margin */
        int fits = append_string_segment(&len, MAX_STRLEN);
        if (!fits) {
            error_fmt("string literal too long (the limit is %d characters)", MAX_STRLEN - 1);
            skip_string_rest();
        } else if (ch() == '"') {
            advance();
        } else {
            error_at("unterminated string literal");
        }
        tok_sval[len] = 0;
        tok_slen = len;

        /* String concatenation: handle arbitrary number of adjacent strings */
        for (;;) {
            skip_ws();
            if (ch() != '"') break;
            advance();
            if (!append_string_segment(&len, MAX_STRLEN)) {
                if (fits)
                    error_fmt("string literal too long (the limit is %d characters)", MAX_STRLEN - 1);
                fits = 0;
                skip_string_rest();
                continue;
            }
            if (ch() == '"') {
                advance();
            } else {
                error_at("unterminated string literal");
                break;
            }
        }
        tok_sval[len] = 0;
        tok_slen = len;
        return TOK_STR_LIT;
    }

    /* Char literal */
    if (c == '\'') {
        advance();
        if (ch() == '\'') {
            error_at("empty character literal");
        }
        if (ch() == '\\') {
            advance();
            tok_ival = parse_escape_sequence();
        } else {
            if (ch() == -1 || ch() == '\n')
                error_at("unterminated character literal");
            tok_ival = ch();
            advance();
        }
        if (ch() == '\'') {
            advance();
        } else if (ch() == -1 || ch() == '\n') {
            error_at("unterminated character literal");
        } else {
            while (src_pos < src_len && ch() != '\'' && ch() != '\n')
                advance();
            if (ch() == '\'') advance();
            error_at("multi-character character literal not supported");
        }
        tok_i64 = (int64_t)tok_ival;
        tok_int_is_64 = 0;
        tok_int_unsigned = 0;
        return TOK_CHAR_LIT;
    }

    /* Multi-char operators */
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

    error_fmt("unexpected character '%c' (0x%02x)", c, c);
    /* Skip unexpected chars iteratively instead of recursing */
    while (src_pos < src_len) {
        int nc = ch();
        if (nc == -1) return TOK_EOF;
        if (isalpha(nc) || nc == '_' || isdigit(nc) || nc == '"' || nc == '\'' ||
            nc == '(' || nc == ')' || nc == '{' || nc == '}' || nc == ';' ||
            nc == '#' || nc == '+' || nc == '-' || nc == '*' || nc == '/' ||
            nc == '=' || nc == '<' || nc == '>' || nc == '!' || nc == '&' ||
            nc == '|' || nc == '^' || nc == '~' || nc == '?' || nc == ':' ||
            nc == ',' || nc == '.' || nc == '[' || nc == ']' || nc == '%')
            goto restart;
        advance();
        error_fmt("unexpected character '%c' (0x%02x)", nc, nc);
    }
    return TOK_EOF;
}

int next_token(void) {
    /* write the new token's text into the other buffer */
    tok_sval = (tok_sval == sval_buf_a) ? sval_buf_b : sval_buf_a;
    do {
        tok = lex_raw();
    } while (tok == TOK_PP_DONE);
    return tok;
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
    switch (t) {
    case TOK_EOF: return "end-of-file";
    case TOK_NAME: return "identifier";
    case TOK_INT_LIT: return "integer literal";
    case TOK_FLOAT_LIT: return "float literal";
    case TOK_DOUBLE_LIT: return "double literal";
    case TOK_STR_LIT: return "string literal";
    case TOK_CHAR_LIT: return "char literal";
    case TOK_LPAREN: return "'('";
    case TOK_RPAREN: return "')'";
    case TOK_LBRACE: return "'{'";
    case TOK_RBRACE: return "'}'";
    case TOK_SEMI: return "';'";
    case TOK_COMMA: return "','";
    case TOK_PLUS: return "'+'";
    case TOK_MINUS: return "'-'";
    case TOK_STAR: return "'*'";
    case TOK_SLASH: return "'/'";
    case TOK_ASSIGN: return "'='";
    case TOK_EQ: return "'=='";
    case TOK_NE: return "'!='";
    case TOK_LT: return "'<'";
    case TOK_GT: return "'>'";
    case TOK_LE: return "'<='";
    case TOK_GE: return "'>='";
    case TOK_IF: return "'if'";
    case TOK_ELSE: return "'else'";
    case TOK_FOR: return "'for'";
    case TOK_WHILE: return "'while'";
    case TOK_DO: return "'do'";
    case TOK_RETURN: return "'return'";
    case TOK_INT: return "'int'";
    case TOK_FLOAT: return "'float'";
    case TOK_VOID: return "'void'";
    case TOK_COLON: return "':'";
    case TOK_STRUCT: return "'struct'";
    case TOK_DOT: return "'.'";
    case TOK_ARROW: return "'->'";
    default: return "<token>";
    }
}
