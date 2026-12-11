/*
 * preproc.c — the preprocessor directives of c2wasm
 *
 *   #include <conez_api.h>  the ConeZ API: its functions and constants
 *   #include <anything.h>   nothing to read (the types are built in)
 *   #include "file.h"       a real file, compiled in place
 *   #define NAME text       object-like macros (the lexer expands them)
 *   #undef
 *   #if / #ifdef / #ifndef / #elif / #else / #endif
 *   #error / #warning / #pragma once
 *
 * The lexer calls preproc_line() when it meets a '#' at the start of a
 * line. Directives are read through the lexer's character functions, so
 * line continuations work in them as everywhere else.
 */
#include "c2wasm.h"

#ifndef is_ident_char
#define is_ident_start cw_is_ident_start
#define is_ident_char  cw_is_ident_char
#endif

#define MAX_IFDEF_DEPTH 32
static uint8_t ifdef_skip[MAX_IFDEF_DEPTH];
static uint8_t ifdef_had_else[MAX_IFDEF_DEPTH];
static uint8_t ifdef_taken[MAX_IFDEF_DEPTH];
static int ifdef_line[MAX_IFDEF_DEPTH];
static int ifdef_depth;
static int ifdef_overflow;  /* excess nesting beyond MAX_IFDEF_DEPTH */
static int cond_base;       /* nesting at the start of the current file */

static int pp_depth;        /* recursion depth of the #if evaluator */
static int pp_tok;          /* its current token */
static int pp_err;          /* it has reported an error for this line */

/* Files that said #pragma once (NUL-separated paths). */
static char *once_paths;
static int once_len, once_cap;

void preproc_reset(void) {
    cw_free(once_paths);
    once_paths = NULL;
    once_len = once_cap = 0;
}

void preproc_init(void) {
    ifdef_depth = 0;
    ifdef_overflow = 0;
    cond_base = 0;
    pp_depth = 0;
    preproc_reset();
}

int preproc_skipping(void) {
    if (ifdef_overflow > 0) return 1;
    for (int i = 0; i < ifdef_depth; i++)
        if (ifdef_skip[i]) return 1;
    return 0;
}

/* A file starts: the #if ... #endif groups in it must balance within it.
 * Returns what to hand to cw_pp_file_end() when it is finished. */
int cw_pp_file_begin(void) {
    int saved = cond_base;
    cond_base = ifdef_depth + ifdef_overflow;
    return saved;
}

void cw_pp_file_end(int saved_base) {
    if (ifdef_depth + ifdef_overflow > cond_base) {
        int line = (ifdef_depth > 0 && ifdef_depth <= MAX_IFDEF_DEPTH) ? ifdef_line[ifdef_depth - 1] : 0;
        error_fmt("missing #endif: the #if / #ifdef at line %d is still open at the end of the file", line);
        ifdef_overflow = 0;
        if (ifdef_depth > cond_base) ifdef_depth = cond_base;
    }
    cond_base = saved_base;
}

/* Store a macro's replacement text (heap copy; NULL for an empty one). */
void set_macro_val(Symbol *s, const char *value) {
    char *copy = NULL;
    if (value && value[0]) {
        size_t len = strlen(value);
        copy = (char *)cw_malloc(len + 1);      /* before the old one goes */
        memcpy(copy, value, len + 1);
    }
    cw_free(s->macro_val);
    s->macro_val = copy;
}

/* C name → import ID mapping for conez_api.h functions */
typedef struct {
    const char *c_name;
    int imp_id;
    CType ret_type;
    int nparam;
    CType params[8];
} ApiFunc;

static const ApiFunc api_funcs[] = {
    {"delay_ms",        IMP_DELAY_MS,       CT_VOID,  1, {CT_INT}},
    {"millis",          IMP_MILLIS,          CT_INT,   0, {}},
    {"get_param",       IMP_GET_PARAM,       CT_INT,   1, {CT_INT}},
    {"set_param",       IMP_SET_PARAM,       CT_VOID,  2, {CT_INT, CT_INT}},
    {"should_stop",     IMP_SHOULD_STOP,     CT_INT,   0, {}},
    {"led_set_pixel",   IMP_LED_SET_PIXEL,   CT_VOID,  5, {CT_INT,CT_INT,CT_INT,CT_INT,CT_INT}},
    {"led_fill",        IMP_LED_FILL,        CT_VOID,  4, {CT_INT,CT_INT,CT_INT,CT_INT}},
    {"led_show",        IMP_LED_SHOW,        CT_VOID,  0, {}},
    {"led_count",       IMP_LED_COUNT,       CT_INT,   1, {CT_INT}},
    {"led_gamma8",      IMP_LED_GAMMA8,      CT_INT,   1, {CT_INT}},
    {"led_set_gamma",   IMP_LED_SET_GAMMA,   CT_VOID,  1, {CT_INT}},
    {"led_set_buffer",  IMP_LED_SET_BUFFER,  CT_VOID,  3, {CT_INT,CT_INT,CT_INT}},
    {"led_shift",       IMP_LED_SHIFT,       CT_VOID,  5, {CT_INT,CT_INT,CT_INT,CT_INT,CT_INT}},
    {"led_rotate",      IMP_LED_ROTATE,      CT_VOID,  2, {CT_INT,CT_INT}},
    {"led_reverse",     IMP_LED_REVERSE,     CT_VOID,  1, {CT_INT}},
    {"led_set_pixel_hsv",IMP_LED_SET_PIXEL_HSV,CT_VOID,5,{CT_INT,CT_INT,CT_INT,CT_INT,CT_INT}},
    {"led_fill_hsv",    IMP_LED_FILL_HSV,    CT_VOID,  4, {CT_INT,CT_INT,CT_INT,CT_INT}},
    {"hsv_to_rgb",      IMP_HSV_TO_RGB,      CT_INT,   3, {CT_INT,CT_INT,CT_INT}},
    {"rgb_to_hsv",      IMP_RGB_TO_HSV,      CT_INT,   3, {CT_INT,CT_INT,CT_INT}},
    {"print_i32",       IMP_PRINT_I32,       CT_VOID,  1, {CT_INT}},
    {"print_f32",       IMP_PRINT_F32,       CT_VOID,  1, {CT_FLOAT}},
    {"print_f64",       IMP_PRINT_F64,       CT_VOID,  1, {CT_DOUBLE}},
    {"print_str",       IMP_PRINT_STR,       CT_VOID,  2, {CT_INT,CT_INT}},
    {"gps_valid",       IMP_GPS_VALID,       CT_INT,   0, {}},
    {"has_origin",      IMP_HAS_ORIGIN,      CT_INT,   0, {}},
    {"origin_dist",     IMP_ORIGIN_DIST,     CT_FLOAT, 0, {}},
    {"origin_bearing",  IMP_ORIGIN_BEARING,  CT_FLOAT, 0, {}},
    {"get_lat",         IMP_GET_LAT,         CT_FLOAT, 0, {}},
    {"get_lon",         IMP_GET_LON,         CT_FLOAT, 0, {}},
    {"get_alt",         IMP_GET_ALT,         CT_FLOAT, 0, {}},
    {"get_speed",       IMP_GET_SPEED,       CT_FLOAT, 0, {}},
    {"get_dir",         IMP_GET_DIR,         CT_FLOAT, 0, {}},
    {"get_second",      IMP_GET_SECOND,      CT_INT,   0, {}},
    {"get_minute",      IMP_GET_MINUTE,      CT_INT,   0, {}},
    {"get_hour",        IMP_GET_HOUR,        CT_INT,   0, {}},
    {"get_day",         IMP_GET_DAY,         CT_INT,   0, {}},
    {"get_month",       IMP_GET_MONTH,       CT_INT,   0, {}},
    {"get_year",        IMP_GET_YEAR,        CT_INT,   0, {}},
    {"get_day_of_week", IMP_GET_DAY_OF_WEEK, CT_INT,   0, {}},
    {"get_day_of_year", IMP_GET_DAY_OF_YEAR, CT_INT,   0, {}},
    {"get_is_leap_year",IMP_GET_IS_LEAP_YEAR,CT_INT,   0, {}},
    {"time_valid",      IMP_TIME_VALID,      CT_INT,   0, {}},
    {"imu_valid",       IMP_IMU_VALID,       CT_INT,   0, {}},
    {"get_pitch",       IMP_GET_PITCH,       CT_FLOAT, 0, {}},
    {"get_roll",        IMP_GET_ROLL,        CT_FLOAT, 0, {}},
    {"get_yaw",         IMP_GET_YAW,         CT_FLOAT, 0, {}},
    {"get_acc_x",       IMP_GET_ACC_X,       CT_FLOAT, 0, {}},
    {"get_acc_y",       IMP_GET_ACC_Y,       CT_FLOAT, 0, {}},
    {"get_acc_z",       IMP_GET_ACC_Z,       CT_FLOAT, 0, {}},
    {"get_temp",        IMP_GET_TEMP,        CT_FLOAT, 0, {}},
    {"get_humidity",    IMP_GET_HUMIDITY,     CT_FLOAT, 0, {}},
    {"get_brightness",  IMP_GET_BRIGHTNESS,  CT_FLOAT, 0, {}},
    {"random_int",      IMP_RANDOM_INT,      CT_INT,   2, {CT_INT,CT_INT}},
    {"sinf",            IMP_SINF,            CT_FLOAT, 1, {CT_FLOAT}},
    {"cosf",            IMP_COSF,            CT_FLOAT, 1, {CT_FLOAT}},
    {"tanf",            IMP_TANF,            CT_FLOAT, 1, {CT_FLOAT}},
    {"atan2f",          IMP_ATAN2F,          CT_FLOAT, 2, {CT_FLOAT,CT_FLOAT}},
    {"powf",            IMP_POWF,            CT_FLOAT, 2, {CT_FLOAT,CT_FLOAT}},
    {"expf",            IMP_EXPF,            CT_FLOAT, 1, {CT_FLOAT}},
    {"logf",            IMP_LOGF,            CT_FLOAT, 1, {CT_FLOAT}},
    {"log2f",           IMP_LOG2F,           CT_FLOAT, 1, {CT_FLOAT}},
    {"fmodf",           IMP_FMODF,           CT_FLOAT, 2, {CT_FLOAT,CT_FLOAT}},
    {"lut_load",        IMP_LUT_LOAD,        CT_INT,   1, {CT_INT}},
    {"lut_save",        IMP_LUT_SAVE,        CT_INT,   1, {CT_INT}},
    {"lut_check",       IMP_LUT_CHECK,       CT_INT,   1, {CT_INT}},
    {"lut_get",         IMP_LUT_GET,         CT_INT,   1, {CT_INT}},
    {"lut_set",         IMP_LUT_SET,         CT_VOID,  2, {CT_INT,CT_INT}},
    {"lut_size",        IMP_LUT_SIZE,        CT_INT,   0, {}},
    {"wait_pps",        IMP_WAIT_PPS,        CT_INT,   1, {CT_INT}},
    {"wait_param",      IMP_WAIT_PARAM,      CT_INT,   4, {CT_INT,CT_INT,CT_INT,CT_INT}},
    {"cue_playing",     IMP_CUE_PLAYING,     CT_INT,   0, {}},
    {"cue_elapsed",     IMP_CUE_ELAPSED,     CT_LONG_LONG, 0, {}},
    {"get_bat_voltage", IMP_GET_BAT_VOLTAGE, CT_FLOAT, 0, {}},
    {"get_solar_voltage",IMP_GET_SOLAR_VOLTAGE,CT_FLOAT,0, {}},
    {"get_sunrise",     IMP_GET_SUNRISE,     CT_INT,   0, {}},
    {"get_sunset",      IMP_GET_SUNSET,      CT_INT,   0, {}},
    {"sun_valid",       IMP_SUN_VALID,       CT_INT,   0, {}},
    {"is_daylight",     IMP_IS_DAYLIGHT,     CT_INT,   0, {}},
    {"pin_set",         IMP_PIN_SET,         CT_VOID,  1, {CT_INT}},
    {"pin_clear",       IMP_PIN_CLEAR,       CT_VOID,  1, {CT_INT}},
    {"pin_read",        IMP_PIN_READ,        CT_INT,   1, {CT_INT}},
    {"analog_read",     IMP_ANALOG_READ,     CT_INT,   1, {CT_INT}},
    {"gps_present",     IMP_GPS_PRESENT,     CT_INT,   0, {}},
    {"imu_present",     IMP_IMU_PRESENT,     CT_INT,   0, {}},
    {"get_battery_percentage", IMP_GET_BATTERY_PERCENTAGE, CT_FLOAT, 0, {}},
    {"get_battery_runtime",    IMP_GET_BATTERY_RUNTIME,    CT_FLOAT, 0, {}},
    {"get_sun_azimuth", IMP_GET_SUN_AZIMUTH, CT_FLOAT, 0, {}},
    {"get_sun_elevation",IMP_GET_SUN_ELEVATION,CT_FLOAT,0, {}},
    {"asinf",           IMP_ASINF,           CT_FLOAT, 1, {CT_FLOAT}},
    {"acosf",           IMP_ACOSF,           CT_FLOAT, 1, {CT_FLOAT}},
    {"atanf",           IMP_ATANF,           CT_FLOAT, 1, {CT_FLOAT}},
    {"get_origin_lat",  IMP_GET_ORIGIN_LAT,  CT_FLOAT, 0, {}},
    {"get_origin_lon",  IMP_GET_ORIGIN_LON,  CT_FLOAT, 0, {}},
    {"file_open",       IMP_FILE_OPEN,       CT_INT,   2, {CT_INT,CT_INT}},
    {"file_close",      IMP_FILE_CLOSE,      CT_VOID,  1, {CT_INT}},
    {"file_read",       IMP_FILE_READ,       CT_INT,   3, {CT_INT,CT_INT,CT_INT}},
    {"file_write",      IMP_FILE_WRITE,      CT_INT,   3, {CT_INT,CT_INT,CT_INT}},
    {"file_size",       IMP_FILE_SIZE,       CT_INT,   1, {CT_INT}},
    {"file_seek",       IMP_FILE_SEEK,       CT_INT,   3, {CT_INT,CT_INT,CT_INT}},
    {"file_tell",       IMP_FILE_TELL,       CT_INT,   1, {CT_INT}},
    {"file_eof",        IMP_FILE_EOF,        CT_INT,   1, {CT_INT}},
    {"file_truncate",   IMP_FILE_TRUNCATE,   CT_INT,   2, {CT_INT,CT_INT}},
    {"file_flush",      IMP_FILE_FLUSH,      CT_INT,   1, {CT_INT}},
    {"file_readln",     IMP_FILE_READLN,     CT_INT,   3, {CT_INT,CT_INT,CT_INT}},
    {"file_readln_str", IMP_FILE_READLN_STR, CT_INT,   1, {CT_INT}},
    {"file_writeln",    IMP_FILE_WRITELN,    CT_INT,   2, {CT_INT,CT_INT}},
    {"file_stat",       IMP_FILE_STAT,       CT_INT,   2, {CT_INT,CT_INT}},
    {"file_delete",     IMP_FILE_DELETE,     CT_INT,   1, {CT_INT}},
    {"file_rename",     IMP_FILE_RENAME,     CT_INT,   2, {CT_INT,CT_INT}},
    {"file_mkdir",      IMP_FILE_MKDIR,      CT_INT,   1, {CT_INT}},
    {"file_rmdir",      IMP_FILE_RMDIR,      CT_INT,   1, {CT_INT}},
    {"dir_open",        IMP_DIR_OPEN,        CT_INT,   1, {CT_INT}},
    {"dir_read",        IMP_DIR_READ,        CT_INT,   2, {CT_INT,CT_INT}},
    {"dir_close",       IMP_DIR_CLOSE,       CT_VOID,  1, {CT_INT}},
    {"host_snprintf",   IMP_HOST_SNPRINTF,   CT_INT,   4, {CT_INT,CT_INT,CT_INT,CT_INT}},
    {"sin",             IMP_SIN,             CT_DOUBLE, 1, {CT_DOUBLE}},
    {"cos",             IMP_COS,             CT_DOUBLE, 1, {CT_DOUBLE}},
    {"tan",             IMP_TAN,             CT_DOUBLE, 1, {CT_DOUBLE}},
    {"asin",            IMP_ASIN,            CT_DOUBLE, 1, {CT_DOUBLE}},
    {"acos",            IMP_ACOS,            CT_DOUBLE, 1, {CT_DOUBLE}},
    {"atan",            IMP_ATAN,            CT_DOUBLE, 1, {CT_DOUBLE}},
    {"atan2",           IMP_ATAN2,           CT_DOUBLE, 2, {CT_DOUBLE,CT_DOUBLE}},
    {"pow",             IMP_POW,             CT_DOUBLE, 2, {CT_DOUBLE,CT_DOUBLE}},
    {"exp",             IMP_EXP,             CT_DOUBLE, 1, {CT_DOUBLE}},
    {"log",             IMP_LOG,             CT_DOUBLE, 1, {CT_DOUBLE}},
    {"log2",            IMP_LOG2,            CT_DOUBLE, 1, {CT_DOUBLE}},
    {"fmod",            IMP_FMOD,            CT_DOUBLE, 2, {CT_DOUBLE,CT_DOUBLE}},
    {"lerp",            IMP_LERP,            CT_FLOAT,  3, {CT_FLOAT,CT_FLOAT,CT_FLOAT}},
    {"larp",            IMP_LARP,            CT_INT,    8, {CT_INT,CT_INT,CT_INT,CT_INT,CT_INT,CT_INT,CT_INT,CT_INT}},
    {"larpf",           IMP_LARPF,           CT_FLOAT,  8, {CT_FLOAT,CT_FLOAT,CT_FLOAT,CT_FLOAT,CT_FLOAT,CT_FLOAT,CT_FLOAT,CT_INT}},
    {"malloc",          IMP_MALLOC,          CT_INT,    1, {CT_INT}},
    {"free",            IMP_FREE,            CT_VOID,   1, {CT_INT}},
    {"calloc",          IMP_CALLOC,          CT_INT,    2, {CT_INT,CT_INT}},
    {"realloc",         IMP_REALLOC,         CT_INT,    2, {CT_INT,CT_INT}},
    {"get_epoch_ms",    IMP_GET_EPOCH_MS,    CT_LONG_LONG, 0, {}},
    {"get_uptime_ms",   IMP_GET_UPTIME_MS,   CT_LONG_LONG, 0, {}},
    {"get_last_comm_ms",IMP_GET_LAST_COMM_MS,CT_LONG_LONG, 0, {}},
    {"print_i64",       IMP_PRINT_I64,       CT_VOID,  1, {CT_LONG_LONG}},
    {"millis64",        IMP_MILLIS64,        CT_LONG_LONG, 0, {}},
    {"inflate_file",    IMP_INFLATE_FILE,    CT_INT,   2, {CT_INT,CT_INT}},
    {"inflate_file_to_mem", IMP_INFLATE_FILE_TO_MEM, CT_INT, 3, {CT_INT,CT_INT,CT_INT}},
    {"inflate_mem",     IMP_INFLATE_MEM,     CT_INT,   4, {CT_INT,CT_INT,CT_INT,CT_INT}},
    {"deflate_file",    IMP_DEFLATE_FILE,    CT_INT,   2, {CT_INT,CT_INT}},
    {"deflate_mem_to_file", IMP_DEFLATE_MEM_TO_FILE, CT_INT, 3, {CT_INT,CT_INT,CT_INT}},
    {"deflate_mem",     IMP_DEFLATE_MEM,     CT_INT,   4, {CT_INT,CT_INT,CT_INT,CT_INT}},
    /* what the printf and sscanf builtins call, for a program that wants
     * to pass an argument block of its own */
    {"host_printf",     IMP_HOST_PRINTF,     CT_INT,   2, {CT_INT,CT_INT}},
    {"host_sscanf",     IMP_HOST_SSCANF,     CT_INT,   3, {CT_INT,CT_INT,CT_INT}},
    {NULL, 0, 0, 0, {}}
};

/* A function of conez_api.h becomes a symbol the first time the program
 * names it (find_sym calls this when it finds nothing): a program pays, in
 * symbol-table slots, only for what it uses. */
Symbol *cw_api_lookup(const char *name) {
    if (!(cw_hdr_consts & CW_HDR_API)) return NULL;
    for (const ApiFunc *a = api_funcs; a->c_name; a++) {
        if (a->c_name[0] != name[0] || strcmp(a->c_name, name) != 0) continue;
        Symbol *s = add_sym_static(a->c_name, SYM_IMPORT, a->ret_type);
        s->imp_id = a->imp_id;
        s->param_count = a->nparam;
        for (int i = 0; i < a->nparam; i++)
            s->param_types[i] = a->params[i];
        s->scope = 0;
        /* the allocator returns void *: `p = malloc(n)` needs no cast */
        if (a->imp_id == IMP_MALLOC || a->imp_id == IMP_CALLOC || a->imp_id == IMP_REALLOC)
            s->type_info = type_pointer(type_base(CT_VOID));
        return s;
    }
    return NULL;
}

/* ================================================================
 *  Reading a directive line
 * ================================================================ */

#define PCH()   cw_lex_ch()
#define PADV()  cw_lex_advance()

/* At the opening of a block comment: skip it. It may span lines. */
static void pp_skip_comment(void) {
    int start = line_num;
    PADV(); PADV();
    for (;;) {
        int c = PCH();
        if (c < 0) {
            int here = line_num;
            line_num = start;
            error_at("unterminated block comment");
            line_num = here;
            return;
        }
        PADV();
        if (c == '*' && PCH() == '/') { PADV(); return; }
    }
}

/* Skip the rest of the directive; the newline that ends it stays. */
static void skip_to_eol(void) {
    for (;;) {
        int c = PCH();
        if (c < 0 || c == '\n') return;
        if (c == '/' && cw_lex_peek() == '*') { pp_skip_comment(); continue; }
        PADV();
    }
}

/* Skip blanks and comments inside a directive line. A // comment ends the
 * directive (the position is left at its newline). */
static void pp_skip_ws(void) {
    for (;;) {
        int c = PCH();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { PADV(); continue; }
        if (c == '/') {
            int n = cw_lex_peek();
            if (n == '/') { skip_to_eol(); return; }
            if (n == '*') { pp_skip_comment(); continue; }
        }
        return;
    }
}

static int pp_at_eol(void) {
    int c = PCH();
    return c < 0 || c == '\n';
}

static void read_pp_word(char *buf, int max) {
    int i = 0;
    pp_skip_ws();
    while (is_ident_char(PCH()) && i < max - 1)
        buf[i++] = (char)PADV();
    buf[i] = 0;
}

/* Read a directive's identifier operand. An over-long name is an error
 * (the lexer rejects it too), never a silently shortened one. */
static void read_pp_name(char *buf) {
    pp_skip_ws();
    if (!is_ident_start(PCH())) { buf[0] = 0; return; }
    read_pp_word(buf, CW_MAX_IDENT + 1);
    if (is_ident_char(PCH())) {
        error_fmt("identifier too long (the limit is %d): %s...", CW_MAX_IDENT, buf);
        while (is_ident_char(PCH())) PADV();
    }
}

/* Append to a heap buffer that c2wasm_reset() must be able to free if the
 * compile ends while it is being filled. */
static void pp_put(Buf *b, int c) {
    uint8_t *before = b->data;
    buf_byte(b, (uint8_t)c);
    if (b->data != before) {
        cw_unhold(before);
        cw_hold(b->data);
    }
}

/* Read the rest of the directive line as text: comments are removed, a run
 * of blanks (or a comment) becomes one space, continuation lines are
 * joined, string and character literals are copied untouched, and leading
 * / trailing blanks are dropped. Returns a heap string that is held (see
 * cw_hold); the caller releases and frees it. */
static char *read_pp_value(void) {
    Buf b; buf_init(&b);
    int pending_space = 0;
    pp_skip_ws();
    for (;;) {
        int c = PCH();
        if (c < 0 || c == '\n') break;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v' ||
            (c == '/' && (cw_lex_peek() == '/' || cw_lex_peek() == '*'))) {
            pp_skip_ws();
            pending_space = 1;
            continue;
        }
        if (pending_space && b.len > 0) pp_put(&b, ' ');
        pending_space = 0;
        pp_put(&b, PADV());
        if (c == '"' || c == '\'') {
            int q = c;
            while ((c = PCH()) >= 0 && c != '\n') {
                pp_put(&b, PADV());
                if (c == q) break;
                if (c == '\\' && PCH() >= 0 && PCH() != '\n') pp_put(&b, PADV());
            }
        }
    }
    pp_put(&b, 0);
    return (char *)b.data;
}

/* ================================================================
 *  #if constant expressions
 *
 *  The tokens come from the lexer in directive mode (cw_lex_pp_token), so
 *  a macro is replaced by its text exactly as in ordinary code, `defined`
 *  is already a 0 or 1, and a character or integer literal has the value
 *  it has everywhere else. Values are intmax_t / uintmax_t (C11 6.10.1p4).
 *  Operators, loosest first:  ?:  ||  &&  |  ^  &  == !=  < > <= >=
 *  << >>  + -  * / %  and unary ! ~ - +. A name that is not a macro is 0.
 *
 *  `eval` is 0 for an operand whose value cannot matter (the right side of
 *  0 && x, the unused side of ?:): a division by zero there is not an
 *  error.
 * ================================================================ */

typedef struct {
    uint64_t bits;
    int is_unsigned;
} PPVal;

static PPVal pp_make(uint64_t bits, int is_unsigned) {
    PPVal v;
    v.bits = bits;
    v.is_unsigned = is_unsigned;
    return v;
}

static void pp_next(void) { pp_tok = cw_lex_pp_token(); }

/* One message per #if: the first, which may be the lexer's (had_error is
 * cleared while the expression is read, see pp_eval_if). */
static void pp_error(const char *msg) {
    if (!pp_err && !had_error) error_at(msg);
    pp_err = 1;
}

/* The evaluator is recursive (parentheses, operands): a limit keeps a
 * pathological #if from overflowing the C stack. */
static int pp_enter(void) {
    if (pp_err) return 0;
    if (pp_depth >= CW_MAX_PP_DEPTH || cw_stack_tight(CW_STACK_RESERVE)) {
        if (!pp_err)
            error_fmt("#if expression nested too deeply (limit %d)", CW_MAX_PP_DEPTH);
        pp_err = 1;
        return 0;
    }
    pp_depth++;
    return 1;
}
static void pp_leave(void) { pp_depth--; }

static PPVal pp_cond(int eval);

static PPVal pp_primary(void) {
    PPVal v = pp_make(0, 0);
    switch (pp_tok) {
    case TOK_INT_LIT:
        /* unsigned only with a U suffix, or when it does not fit intmax_t */
        v = pp_make((uint64_t)tok_i64, cw_tok_int_has_u || tok_i64 < 0);
        pp_next();
        return v;
    case TOK_CHAR_LIT:
        v = pp_make((uint64_t)(int64_t)tok_ival, 0);
        pp_next();
        return v;
    case TOK_NAME:              /* not a macro: 0 */
        pp_next();
        return v;
    case TOK_LPAREN:
        pp_next();
        if (!pp_enter()) return v;
        v = pp_cond(1);
        pp_leave();
        if (pp_tok == TOK_RPAREN) pp_next();
        else pp_error("expected ')' in #if expression");
        return v;
    case TOK_FLOAT_LIT:
    case TOK_DOUBLE_LIT:
        pp_error("floating-point constant in #if expression");
        return v;
    case TOK_STR_LIT:
        pp_error("string literal in #if expression");
        return v;
    case TOK_EOF:
        pp_error("#if expression is incomplete (a value is missing)");
        return v;
    default:
        pp_error("invalid #if expression");
        return v;
    }
}

static PPVal pp_unary(void) {
    int op = pp_tok;
    if (op == TOK_BANG || op == TOK_TILDE || op == TOK_MINUS || op == TOK_PLUS) {
        pp_next();
        if (!pp_enter()) return pp_make(0, 0);
        PPVal v = pp_unary();
        pp_leave();
        if (op == TOK_BANG) return pp_make(v.bits == 0, 0);
        if (op == TOK_TILDE) return pp_make(~v.bits, v.is_unsigned);
        if (op == TOK_MINUS) return pp_make(0ULL - v.bits, v.is_unsigned);
        return v;
    }
    return pp_primary();
}

static int pp_prec(int t) {
    switch (t) {
    case TOK_OR_OR:    return 1;
    case TOK_AND_AND:  return 2;
    case TOK_PIPE:     return 3;
    case TOK_CARET:    return 4;
    case TOK_AMP:      return 5;
    case TOK_EQ: case TOK_NE: return 6;
    case TOK_LT: case TOK_GT: case TOK_LE: case TOK_GE: return 7;
    case TOK_LSHIFT: case TOK_RSHIFT: return 8;
    case TOK_PLUS: case TOK_MINUS: return 9;
    case TOK_STAR: case TOK_SLASH: case TOK_PERCENT: return 10;
    default: return -1;
    }
}

static PPVal pp_apply(int op, PPVal l, PPVal r, int eval) {
    int u = l.is_unsigned || r.is_unsigned;
    uint64_t lu = l.bits, ru = r.bits;
    int64_t ls = (int64_t)l.bits, rs = (int64_t)r.bits;
    switch (op) {
    case TOK_PIPE:   return pp_make(lu | ru, u);
    case TOK_CARET:  return pp_make(lu ^ ru, u);
    case TOK_AMP:    return pp_make(lu & ru, u);
    case TOK_EQ:     return pp_make(lu == ru, 0);
    case TOK_NE:     return pp_make(lu != ru, 0);
    case TOK_LT:     return pp_make(u ? (lu < ru) : (ls < rs), 0);
    case TOK_GT:     return pp_make(u ? (lu > ru) : (ls > rs), 0);
    case TOK_LE:     return pp_make(u ? (lu <= ru) : (ls <= rs), 0);
    case TOK_GE:     return pp_make(u ? (lu >= ru) : (ls >= rs), 0);
    /* the type of a shift is that of its left operand */
    case TOK_LSHIFT: return pp_make(lu << (ru & 63), l.is_unsigned);
    case TOK_RSHIFT:
        if (l.is_unsigned || ls >= 0) return pp_make(lu >> (ru & 63), l.is_unsigned);
        return pp_make(~(~lu >> (ru & 63)), 0);
    case TOK_PLUS:   return pp_make(lu + ru, u);
    case TOK_MINUS:  return pp_make(lu - ru, u);
    case TOK_STAR:   return pp_make(lu * ru, u);
    case TOK_SLASH:
    case TOK_PERCENT:
        if (!ru) {
            if (eval) pp_error("division by zero in #if expression");
            return pp_make(0, u);
        }
        if (u) return pp_make(op == TOK_SLASH ? lu / ru : lu % ru, 1);
        if (rs == -1) return pp_make(op == TOK_SLASH ? 0ULL - lu : 0, 0);   /* also INT64_MIN / -1 */
        return pp_make((uint64_t)(op == TOK_SLASH ? ls / rs : ls % rs), 0);
    default:
        return pp_make(0, 0);
    }
}

static PPVal pp_binary(int min_prec, int eval) {
    PPVal left = pp_unary();
    for (;;) {
        int op = pp_tok;
        int prec = pp_prec(op);
        if (prec < min_prec || pp_err) break;
        pp_next();
        int reval = eval;
        if (op == TOK_AND_AND) reval = eval && left.bits != 0;
        else if (op == TOK_OR_OR) reval = eval && left.bits == 0;
        if (!pp_enter()) break;
        PPVal right = pp_binary(prec + 1, reval);
        pp_leave();
        if (op == TOK_AND_AND) left = pp_make(left.bits != 0 && right.bits != 0, 0);
        else if (op == TOK_OR_OR) left = pp_make(left.bits != 0 || right.bits != 0, 0);
        else left = pp_apply(op, left, right, reval);
    }
    return left;
}

/* conditional-expression:  a ? b : c */
static PPVal pp_cond(int eval) {
    PPVal c = pp_binary(1, eval);
    if (pp_tok != TOK_QUESTION || pp_err) return c;
    pp_next();
    if (!pp_enter()) return c;
    PPVal a = pp_cond(eval && c.bits != 0);
    PPVal b = pp_make(0, 0);
    if (pp_tok == TOK_COLON) {
        pp_next();
        b = pp_cond(eval && c.bits == 0);
    } else {
        pp_error("expected ':' in #if expression");
    }
    pp_leave();
    int u = a.is_unsigned || b.is_unsigned;
    return pp_make(c.bits != 0 ? a.bits : b.bits, u);
}

/* Evaluate the rest of the current line as a #if expression. An invalid
 * one is reported and counts as false. */
static int pp_eval_if(void) {
    int had = had_error;
    had_error = 0;
    pp_depth = 0;
    pp_err = 0;
    cw_lex_pp_begin();
    pp_next();
    PPVal v = pp_make(0, 0);
    if (pp_tok == TOK_EOF) {
        pp_error("#if needs an expression");
    } else {
        v = pp_cond(1);
        if (pp_tok != TOK_EOF) pp_error("invalid #if expression");
    }
    cw_lex_pp_end();
    if (had_error) pp_err = 1;
    had_error |= had;
    return !pp_err && v.bits != 0;
}

/* ================================================================
 *  #include
 * ================================================================ */

static int once_seen(const char *path) {
    for (int i = 0; i < once_len; ) {
        if (strcmp(once_paths + i, path) == 0) return 1;
        i += (int)strlen(once_paths + i) + 1;
    }
    return 0;
}

static void once_add(const char *path) {
    int n = (int)strlen(path) + 1;
    if (once_seen(path)) return;
    if (once_len + n > once_cap) {
        int ncap = once_cap ? once_cap * 2 : 64;
        while (ncap < once_len + n) ncap *= 2;
        once_paths = (char *)cw_realloc(once_paths, (size_t)ncap);
        once_cap = ncap;
    }
    memcpy(once_paths + once_len, path, (size_t)n);
    once_len += n;
}

/* #include. <name> is compiler-internal: <conez_api.h> makes the ConeZ API
 * known, and <stdint.h>, <stdbool.h> and every other angle-bracket header
 * are not read (their types are built in; the standard ones define the
 * few constants C puts there). "name" is a real user file: it is read and
 * becomes the text being lexed until its end (see the input stack in
 * lexer.c). */
/* Collapse "./", "//" and "dir/../" in a path, in place: a header reached
 * by two routes then has one name, which is what #pragma once and the
 * messages go by. */
static void path_collapse(char *p) {
    char *in = p, *out = p, *root;
    if (*in == '/') *out++ = *in++;
    root = out;
    while (*in) {
        char *seg = in;
        while (*in && *in != '/') in++;
        int len = (int)(in - seg);
        int slash = (*in == '/');
        if (slash) in++;
        if (len == 0 || (len == 1 && seg[0] == '.')) continue;
        if (len == 2 && seg[0] == '.' && seg[1] == '.' && out > root) {
            /* out is just past "prev/": drop prev, unless it is ".." itself */
            char *prev = out - 1;
            while (prev > root && prev[-1] != '/') prev--;
            if (!(out - 1 - prev == 2 && prev[0] == '.' && prev[1] == '.')) {
                out = prev;
                continue;
            }
        }
        memmove(out, seg, (size_t)len);
        out += len;
        if (slash) *out++ = '/';
    }
    *out = 0;
}

static void pp_include_file(const char *name, int n) {
    /* The name is relative to the directory of the including file, or to
     * the current directory if that is unknown. (Everything is built on
     * the heap: this can run at the bottom of the parser's recursion,
     * where a path buffer on the stack is what the device has least of.) */
    int dlen = 0;
    if (src_file) {
        const char *slash = strrchr(src_file, '/');
        if (slash) dlen = (int)(slash - src_file + 1);
    }
    if (dlen > 255) {
        error_at("#include: file name missing or too long");
        return;
    }
    char *hfile = (char *)cw_hold(cw_malloc((size_t)(dlen + n + 1)));
    if (dlen) memcpy(hfile, src_file, (size_t)dlen);
    memcpy(hfile + dlen, name, (size_t)n + 1);
    path_collapse(hfile);
    size_t hlen = strlen(hfile);

    /* Where the file really is: an embedder whose source names are not
     * host paths (the firmware: "/demo.c" on the LittleFS mount) says
     * what to put in front. Messages and __FILE__ keep the short name. */
    char *opath = NULL;
    if (cw_include_root && cw_include_root[0]) {
        size_t rl = strlen(cw_include_root);
        opath = (char *)cw_hold(cw_malloc(rl + hlen + 1));
        memcpy(opath, cw_include_root, rl);
        memcpy(opath + rl, hfile, hlen + 1);
    }

    char *hdata = NULL;
    long hsz = -1;
    if (once_seen(hfile)) {
        /* it said #pragma once */
    } else if (cw_input_include_depth() >= CW_MAX_INCLUDE_DEPTH) {
        /* A file that includes itself, directly or through others, would
         * never end: the depth limit catches it. */
        error_fmt("#include nested too deeply (limit %d) at \"%s\": does a header include itself?",
                  CW_MAX_INCLUDE_DEPTH, hfile);
    } else if (cw_stack_tight(CW_STACK_RESERVE_INCLUDE)) {
        /* Opening and reading a file takes more stack than anything else
         * the compiler does. */
        error_fmt("#include \"%s\": not enough stack left at this nesting depth "
                  "(move the #include out of the nested code)", hfile);
    } else {
        /* Nothing between fopen and fclose can end the compile (no cw_
         * allocation, no message), so the file is always closed. */
        int failed = 0;
        FILE *hf = fopen(opath ? opath : hfile, "rb");
        if (!hf) {
            failed = 1;
        } else {
            if (fseek(hf, 0, SEEK_END) == 0) hsz = ftell(hf);
            if (hsz < 0 || hsz > 0x100000 || fseek(hf, 0, SEEK_SET) != 0) {
                failed = 2;
            } else {
                hdata = (char *)malloc((size_t)hsz + 2);
                if (!hdata || (hsz > 0 && (long)fread(hdata, 1, (size_t)hsz, hf) != hsz)) {
                    free(hdata);
                    hdata = NULL;
                    failed = 2;
                }
            }
            fclose(hf);
        }
        if (failed == 1) error_fmt("cannot open header file '%s'", hfile);
        else if (failed) error_fmt("cannot read header file '%s'", hfile);
    }
    if (opath) {
        cw_unhold(opath);
        cw_free(opath);
    }
    if (!hdata) {
        cw_unhold(hfile);
        cw_free(hfile);
        return;
    }
    /* Ensure trailing newline so the final line parses cleanly. */
    hdata[hsz] = '\n';
    hdata[hsz + 1] = 0;

    /* From here the input stack owns both blocks: whatever ends the
     * compile, lex_reset() frees them. */
    cw_unhold(hfile);
    if (!cw_input_push_include(hdata, (int)hsz + 1, hfile)) {
        error_fmt("#include nested too deeply at \"%s\"", hfile);
        free(hdata);
        cw_free(hfile);
        return;
    }
    cw_scan_addr_taken(hdata, (int)hsz);
}

/* #include. <name> is compiler-internal: <conez_api.h> makes the ConeZ API
 * known, and <stdint.h>, <stdbool.h> and every other angle-bracket header
 * are not read (their types are built in; the standard ones define the
 * few constants C puts there). "name" is a real user file: it is read and
 * becomes the text being lexed until its end (see the input stack in
 * lexer.c). */
static CW_NOINLINE void pp_include(void) {
    Buf nb; buf_init(&nb);
    int n = 0, c, close;
    pp_skip_ws();
    c = PCH();
    if (c != '<' && c != '"') {
        error_at("#include needs \"file\" or <file>");
        skip_to_eol();
        return;
    }
    close = (c == '<') ? '>' : '"';
    PADV();
    while ((c = PCH()) >= 0 && c != '\n' && c != close) {
        if (n < 255) pp_put(&nb, c);
        n++;
        PADV();
    }
    pp_put(&nb, 0);
    char *name = (char *)nb.data;       /* held */
    if (c != close) {
        error_fmt("#include: missing closing '%c'", close);
        skip_to_eol();
    } else {
        PADV();
        skip_to_eol();      /* the including file continues after this line */
        if (n <= 0 || n > 255) {
            error_at("#include: file name missing or too long");
        } else if (close == '"') {
            pp_include_file(name, n);
        } else if (strcmp(name, "conez_api.h") == 0) {
            cw_hdr_consts |= CW_HDR_API | CW_HDR_BOOL | CW_HDR_NULL | CW_HDR_MATH;
        } else if (strcmp(name, "stdbool.h") == 0) {
            cw_hdr_consts |= CW_HDR_BOOL;
        } else if (strcmp(name, "stddef.h") == 0 || strcmp(name, "stdlib.h") == 0 ||
                   strcmp(name, "stdio.h") == 0 || strcmp(name, "string.h") == 0) {
            cw_hdr_consts |= CW_HDR_NULL;
        } else if (strcmp(name, "math.h") == 0) {
            cw_hdr_consts |= CW_HDR_MATH;
        }
    }
    cw_unhold(name);
    cw_free(name);
}

/* ================================================================
 *  Directives
 * ================================================================ */

static void cond_push(int taken) {
    if (ifdef_depth >= MAX_IFDEF_DEPTH) {
        if (!preproc_skipping())
            error_fmt("#if nested too deeply (limit %d)", MAX_IFDEF_DEPTH);
        ifdef_overflow++;
        return;
    }
    ifdef_skip[ifdef_depth] = (uint8_t)!taken;
    ifdef_taken[ifdef_depth] = (uint8_t)taken;
    ifdef_had_else[ifdef_depth] = 0;
    ifdef_line[ifdef_depth] = line_num;
    ifdef_depth++;
}

/* #elif / #else / #endif: is there an #if of this file to go with it? */
static int cond_open(const char *directive) {
    if (ifdef_depth + ifdef_overflow > cond_base) return 1;
    error_fmt("#%s without a matching #if", directive);
    return 0;
}

static CW_NOINLINE void pp_define(void) {
    char name[CW_MAX_IDENT + 1];
    read_pp_name(name);
    if (!name[0]) {
        error_at("#define needs a macro name");
        skip_to_eol();
        return;
    }
    if (cw_lex_is_predefined(name) || strcmp(name, "defined") == 0) {
        error_fmt("'%s' cannot be redefined", name);
        skip_to_eol();
        return;
    }
    /* '(' directly after the name makes it a function-like macro */
    if (PCH() == '(') {
        error_fmt("function-like macros are not supported: #define %s(...) "
                  "(write a function instead)", name);
        skip_to_eol();      /* with its continuation lines */
        return;
    }
    char *value = read_pp_value();      /* held */
    /* the replacement text may contain &name */
    cw_scan_addr_taken(value, (int)strlen(value));

    Symbol *sym = find_sym_kind(name, SYM_DEFINE);
    if (!sym) {
        /* reuse the slot of an #undef'd macro before taking a new one */
        for (int i = 0; i < nsym && !sym; i++)
            if (syms[i].kind == SYM_DEAD) sym = &syms[i];
        if (sym) {
            char *copy = (char *)cw_malloc(strlen(name) + 1);
            strcpy(copy, name);
            sym->kind = SYM_DEFINE;
            sym->name = copy;
            sym->name_owned = 1;
        } else {
            sym = add_sym(name, SYM_DEFINE, CT_INT);
        }
        sym->scope = 0;
    }
    set_macro_val(sym, value);
    cw_unhold(value);
    cw_free(value);
}

int preproc_line(void) {
    char directive[16];
    int dline = line_num;   /* where the directive starts (it may continue on more lines) */
    PADV();     /* the '#' */
    read_pp_word(directive, sizeof(directive));

    /* In a group that is not compiled only the conditional directives
     * count; anything else, valid or not, is passed over. */
    if (preproc_skipping()) {
        /* Check if skip is due to outer levels (not just current) */
        int outer_skip = (ifdef_overflow > 0);
        for (int i = 0; i < ifdef_depth - 1; i++)
            if (ifdef_skip[i]) { outer_skip = 1; break; }

        if (strcmp(directive, "ifdef") == 0 || strcmp(directive, "ifndef") == 0 ||
            strcmp(directive, "if") == 0) {
            cond_push(0);       /* no branch of it is compiled */
        } else if (strcmp(directive, "elif") == 0) {
            if (!outer_skip && cond_open("elif")) {
                if (ifdef_had_else[ifdef_depth - 1])
                    error_at("#elif after #else");
                if (!ifdef_taken[ifdef_depth - 1]) {
                    if (pp_eval_if()) {
                        ifdef_skip[ifdef_depth - 1] = 0;
                        ifdef_taken[ifdef_depth - 1] = 1;
                    }
                } else {
                    ifdef_skip[ifdef_depth - 1] = 1;
                }
            }
        } else if (strcmp(directive, "else") == 0) {
            if (!outer_skip && cond_open("else")) {
                if (ifdef_had_else[ifdef_depth - 1])
                    error_at("#else after #else");
                ifdef_had_else[ifdef_depth - 1] = 1;
                if (!ifdef_taken[ifdef_depth - 1]) {
                    ifdef_skip[ifdef_depth - 1] = 0;
                    ifdef_taken[ifdef_depth - 1] = 1;
                } else {
                    ifdef_skip[ifdef_depth - 1] = 1;
                }
            }
        } else if (strcmp(directive, "endif") == 0) {
            if (cond_open("endif")) {
                if (ifdef_overflow > 0) ifdef_overflow--;
                else ifdef_depth--;
            }
        }
        skip_to_eol();
        return 1;
    }

    if (!directive[0]) {
        /* "#" alone on a line is allowed and does nothing */
        pp_skip_ws();
        if (!pp_at_eol()) error_at("invalid preprocessing directive");
    } else if (strcmp(directive, "include") == 0) {
        pp_include();
        return 1;
    } else if (strcmp(directive, "define") == 0) {
        pp_define();
    } else if (strcmp(directive, "undef") == 0) {
        char name[CW_MAX_IDENT + 1];
        read_pp_name(name);
        if (!name[0]) {
            error_at("#undef needs a macro name");
        } else if (cw_lex_is_predefined(name)) {
            error_fmt("'%s' cannot be undefined", name);
        } else {
            Symbol *existing = find_sym_kind(name, SYM_DEFINE);
            if (existing) {
                /* The slot stays where it is (the parser may hold pointers to
                 * its neighbours) and is reused by a later #define. */
                cw_sym_release(existing);
                existing->kind = SYM_DEAD;
                existing->scope = 0;
            }
        }
    } else if (strcmp(directive, "ifdef") == 0 || strcmp(directive, "ifndef") == 0) {
        char name[CW_MAX_IDENT + 1];
        read_pp_name(name);
        int defined = 0;
        if (!name[0]) error_fmt("#%s needs a macro name", directive);
        else defined = cw_macro_defined(name);
        cond_push(directive[2] == 'n' ? !defined : defined);
    } else if (strcmp(directive, "if") == 0) {
        int line = line_num;
        int v = pp_eval_if();
        cond_push(v);
        if (ifdef_overflow == 0) ifdef_line[ifdef_depth - 1] = line;
    } else if (strcmp(directive, "elif") == 0) {
        if (cond_open("elif")) {
            if (ifdef_had_else[ifdef_depth - 1])
                error_at("#elif after #else");
            /* The branch being compiled ends here; the rest of the chain
             * is skipped, and its conditions are not evaluated. */
            ifdef_taken[ifdef_depth - 1] = 1;
            ifdef_skip[ifdef_depth - 1] = 1;
        }
    } else if (strcmp(directive, "else") == 0) {
        if (cond_open("else")) {
            if (ifdef_had_else[ifdef_depth - 1])
                error_at("#else after #else");
            ifdef_had_else[ifdef_depth - 1] = 1;
            ifdef_taken[ifdef_depth - 1] = 1;
            ifdef_skip[ifdef_depth - 1] = 1;
        }
    } else if (strcmp(directive, "endif") == 0) {
        if (cond_open("endif")) ifdef_depth--;
    } else if (strcmp(directive, "error") == 0 || strcmp(directive, "warning") == 0) {
        char *msg = read_pp_value();    /* held */
        int eline = line_num;
        line_num = dline;       /* as C compilers report it: the directive's first line */
        if (directive[0] == 'e') error_fmt("#error %.200s", msg);
        else warn_fmt("#warning %.200s", msg);
        line_num = eline;
        cw_unhold(msg);
        cw_free(msg);
    } else if (strcmp(directive, "pragma") == 0) {
        char what[16];
        read_pp_word(what, sizeof(what));
        if (strcmp(what, "once") == 0) {
            /* only an included file can be included again */
            if (cw_input_include_depth() > 0 && src_file) once_add(src_file);
        } else {
            warn_fmt("#pragma %s ignored", what[0] ? what : "(empty)");
        }
    } else if (strcmp(directive, "line") == 0) {
        error_at("#line is not supported");
    } else {
        error_fmt("unknown preprocessing directive #%s", directive);
    }
    skip_to_eol();
    return 1;
}
