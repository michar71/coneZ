/*
 * preproc.c — minimal C preprocessor for c2wasm
 *
 * Handles:
 *   #include <conez_api.h>  → registers all ConeZ API imports
 *   #include <anything.h>   → compiler-internal no-op (stdint.h, etc.)
 *   #include "file.h"       → splices a real user file into the source
 *   #define NAME value      → macro table
 *   #ifdef / #ifndef / #else / #endif / #if 0
 */
#include "c2wasm.h"

#ifndef is_ident_char
#define is_ident_start cw_is_ident_start
#define is_ident_char  cw_is_ident_char
#endif

#define MAX_IFDEF_DEPTH 32
static int ifdef_skip[MAX_IFDEF_DEPTH];
static int ifdef_had_else[MAX_IFDEF_DEPTH];
static int ifdef_taken[MAX_IFDEF_DEPTH];
static int ifdef_depth;
static int ifdef_overflow;  /* excess nesting beyond MAX_IFDEF_DEPTH */

static int api_registered;
static int pp_predefined_counter;
static int pp_depth;        /* recursion depth of the #if evaluator */

void preproc_init(void) {
    ifdef_depth = 0;
    ifdef_overflow = 0;
    api_registered = 0;
    pp_predefined_counter = 0;
    pp_depth = 0;
}

int preproc_skipping(void) {
    if (ifdef_overflow > 0) return 1;
    for (int i = 0; i < ifdef_depth; i++)
        if (ifdef_skip[i]) return 1;
    return 0;
}

/* Store a macro's replacement text (heap copy; NULL for an empty one). */
void set_macro_val(Symbol *s, const char *value) {
    cw_free(s->macro_val);
    s->macro_val = NULL;
    if (value && value[0]) {
        size_t len = strlen(value);
        s->macro_val = (char *)cw_malloc(len + 1);
        memcpy(s->macro_val, value, len + 1);
    }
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
    {NULL, 0, 0, 0, {}}
};

void register_api_imports(void) {
    if (api_registered) return;
    api_registered = 1;

    for (const ApiFunc *a = api_funcs; a->c_name; a++) {
        Symbol *s = add_sym_static(a->c_name, SYM_IMPORT, a->ret_type);
        s->imp_id = a->imp_id;
        s->param_count = a->nparam;
        for (int i = 0; i < a->nparam; i++)
            s->param_types[i] = a->params[i];
        s->scope = 0;
        /* the allocator returns void *: `p = malloc(n)` needs no cast */
        if (a->imp_id == IMP_MALLOC || a->imp_id == IMP_CALLOC || a->imp_id == IMP_REALLOC)
            s->type_info = type_pointer(type_base(CT_VOID));
    }

    /* Register host_printf as a known import (used by printf builtin) */
    Symbol *hp = add_sym_static("host_printf", SYM_IMPORT, CT_INT);
    hp->imp_id = IMP_HOST_PRINTF;
    hp->param_count = 2;
    hp->param_types[0] = CT_INT;
    hp->param_types[1] = CT_INT;
}

static void skip_to_eol(void) {
    while (src_pos < src_len && source[src_pos] != '\n')
        src_pos++;
}

/* A backslash that ends the line (before "\n" or "\r\n")? Returns the
 * number of characters to skip, 0 if it is not a continuation. */
static int pp_continuation(void) {
    if (src_pos >= src_len || source[src_pos] != '\\') return 0;
    if (src_pos + 1 < src_len && source[src_pos + 1] == '\n') return 2;
    if (src_pos + 2 < src_len && source[src_pos + 1] == '\r' && source[src_pos + 2] == '\n') return 3;
    return 0;
}

/* Skip blanks, comments and line continuations inside a directive line.
 * A block comment may run over several lines; a // comment ends the
 * directive (src_pos is left at its newline). */
static void pp_skip_ws(void) {
    for (;;) {
        if (src_pos >= src_len) return;
        char c = source[src_pos];
        if (c == ' ' || c == '\t' || c == '\r') { src_pos++; continue; }
        int cont = pp_continuation();
        if (cont) { src_pos += cont; line_num++; continue; }
        if (c == '/' && src_pos + 1 < src_len && source[src_pos + 1] == '/') {
            skip_to_eol();
            return;
        }
        if (c == '/' && src_pos + 1 < src_len && source[src_pos + 1] == '*') {
            src_pos += 2;
            int found = 0;
            while (src_pos < src_len) {
                if (source[src_pos] == '*' && src_pos + 1 < src_len && source[src_pos + 1] == '/') {
                    src_pos += 2; found = 1; break;
                }
                if (source[src_pos] == '\n') line_num++;
                src_pos++;
            }
            if (!found) error_at("unterminated block comment");
            continue;
        }
        return;
    }
}

static void read_pp_word(char *buf, int max) {
    int i = 0;
    pp_skip_ws();
    while (src_pos < src_len && is_ident_char((unsigned char)source[src_pos]) && i < max - 1)
        buf[i++] = source[src_pos++];
    buf[i] = 0;
}

/* Read a directive's identifier operand. An over-long name is an error
 * (the lexer rejects it too), never a silently shortened one. */
static void read_pp_name(char *buf) {
    read_pp_word(buf, CW_MAX_IDENT + 1);
    if (src_pos < src_len && is_ident_char((unsigned char)source[src_pos])) {
        error_fmt("identifier too long (the limit is %d): %s...", CW_MAX_IDENT, buf);
        while (src_pos < src_len && is_ident_char((unsigned char)source[src_pos])) src_pos++;
    }
}

/* Read the rest of the directive line as text: comments are removed (a
 * block comment becomes one space), continuation lines are joined, string
 * and character literals are copied untouched, and leading / trailing
 * blanks are dropped. Returns a heap string; the caller frees it. */
static char *read_pp_value(void) {
    Buf b; buf_init(&b);
    pp_skip_ws();
    while (src_pos < src_len && source[src_pos] != '\n') {
        char c = source[src_pos];
        int cont = pp_continuation();
        if (cont) {
            src_pos += cont; line_num++;
            while (src_pos < src_len && (source[src_pos] == ' ' || source[src_pos] == '\t'))
                src_pos++;
            continue;
        }
        if (c == '"' || c == '\'') {
            char q = c;
            buf_byte(&b, (uint8_t)c); src_pos++;
            while (src_pos < src_len && source[src_pos] != '\n' && source[src_pos] != q) {
                if (source[src_pos] == '\\' && src_pos + 1 < src_len && source[src_pos + 1] != '\n')
                    buf_byte(&b, (uint8_t)source[src_pos++]);
                buf_byte(&b, (uint8_t)source[src_pos++]);
            }
            if (src_pos < src_len && source[src_pos] == q) { buf_byte(&b, (uint8_t)q); src_pos++; }
            continue;
        }
        if (c == '/' && src_pos + 1 < src_len &&
            (source[src_pos + 1] == '/' || source[src_pos + 1] == '*')) {
            int before = src_pos;
            pp_skip_ws();                     /* consumes the comment */
            if (src_pos > before && src_pos < src_len && source[src_pos] != '\n')
                buf_byte(&b, ' ');
            continue;
        }
        if (c == '\r') { src_pos++; continue; }
        buf_byte(&b, (uint8_t)c);
        src_pos++;
    }
    while (b.len > 0 && (b.data[b.len - 1] == ' ' || b.data[b.len - 1] == '\t')) b.len--;
    buf_byte(&b, 0);
    return (char *)b.data;
}

/* ================================================================
 *  #if constant expression evaluator
 *
 *  Recursive descent with full C operator precedence:
 *    ||  &&  |  ^  &  == !=  < > <= >=  << >>  + -  * / %
 *  Unary: ! ~ - +, defined(), integer literals, macro expansion.
 *  Undefined identifiers evaluate to 0 (per C standard).
 * ================================================================ */

typedef struct {
    uint64_t bits;
    int is_unsigned;
} PPVal;

static PPVal pp_make_u(uint64_t bits, int is_unsigned) {
    PPVal v;
    v.bits = bits;
    v.is_unsigned = is_unsigned;
    return v;
}

static int64_t pp_as_s(PPVal v) { return (int64_t)v.bits; }
static uint64_t pp_as_u(PPVal v) { return v.bits; }
static int pp_truthy(PPVal v) { return v.bits != 0; }

static int pp_classify_unsigned(unsigned long long uv, int has_u, int l_count, int is_decimal) {
    if (l_count >= 2) return has_u || uv > (unsigned long long)LLONG_MAX;
    if (l_count == 1) {
        if (has_u) return 1;
        if (uv <= INT_MAX) return 0;
        if (!is_decimal && uv <= UINT_MAX) return 1;
        return uv > (unsigned long long)LLONG_MAX;
    }
    if (has_u) return 1;
    if (is_decimal) return uv > (unsigned long long)LLONG_MAX;
    if (uv <= INT_MAX) return 0;
    if (uv <= UINT_MAX) return 1;
    return uv > (unsigned long long)LLONG_MAX;
}

static PPVal pp_primary(void);
static PPVal pp_unary(void);
static PPVal pp_expr(int min_prec);

static long long pp_parse_char_escape(void) {
    if (src_pos >= src_len || source[src_pos] == '\n')
        error_at("unterminated escape sequence");

    int c = source[src_pos];
    switch (c) {
    case 'n': src_pos++; return '\n';
    case 't': src_pos++; return '\t';
    case 'r': src_pos++; return '\r';
    case 'a': src_pos++; return '\a';
    case 'b': src_pos++; return '\b';
    case 'f': src_pos++; return '\f';
    case 'v': src_pos++; return '\v';
    case '0':
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
    case '6':
    case '7': {
        int val = 0;
        int n = 0;
        while (src_pos < src_len && source[src_pos] >= '0' && source[src_pos] <= '7' && n < 3) {
            val = (val << 3) + (source[src_pos] - '0');
            src_pos++;
            n++;
        }
        return val;
    }
    case '\\': src_pos++; return '\\';
    case '\'': src_pos++; return '\'';
    case '"': src_pos++; return '"';
    case '?': src_pos++; return '?';
    case 'x': {
        src_pos++;
        int hex_digits = 0;
        int xval = 0;
        while (src_pos < src_len && isxdigit((unsigned char)source[src_pos]) && hex_digits < 2) {
            int d = source[src_pos];
            if (d >= '0' && d <= '9') xval = xval * 16 + d - '0';
            else if (d >= 'a' && d <= 'f') xval = xval * 16 + d - 'a' + 10;
            else xval = xval * 16 + d - 'A' + 10;
            src_pos++;
            hex_digits++;
        }
        if (!hex_digits)
            error_at("invalid hex escape sequence");
        return xval;
    }
    default:
        src_pos++;
        return c;
    }
}

static PPVal pp_eval_text_expr(const char *text) {
    if (!text) return pp_make_u(0, 0);

    char *saved_source = source;
    int saved_src_len = src_len;
    int saved_src_pos = src_pos;
    int saved_line_num = line_num;

    source = (char *)text;
    src_len = (int)strlen(text);
    src_pos = 0;
    line_num = 1;
    pp_skip_ws();
    if (src_pos >= src_len)
        error_at("invalid #if expression");
    PPVal v = pp_expr(0);
    pp_skip_ws();
    if (src_pos < src_len)
        error_at("invalid #if expression");

    source = saved_source;
    src_len = saved_src_len;
    src_pos = saved_src_pos;
    line_num = saved_line_num;

    return v;
}

static PPVal pp_parse_macro_value(const char *text) {
    if (!text || !*text) return pp_make_u(0, 0);

    const char *p = text;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '+' || *p == '-') return pp_eval_text_expr(text);
    if (!isdigit((unsigned char)*p)) return pp_eval_text_expr(text);

    char *end = NULL;
    unsigned long long uv = strtoull(p, &end, 0);
    if (end == p) return pp_eval_text_expr(text);

    int has_u = 0, l_count = 0;
    while (*end && (*end == 'u' || *end == 'U' || *end == 'l' || *end == 'L')) {
        if (*end == 'u' || *end == 'U') has_u = 1;
        else if (l_count < 2) l_count++;
        end++;
    }

    while (*end == ' ' || *end == '\t') end++;
    if (*end) return pp_eval_text_expr(text);

    int is_hex = (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'));
    int is_octal = (p[0] == '0' && !is_hex);
    int is_decimal = !(is_hex || is_octal);
    int is_unsigned = pp_classify_unsigned(uv, has_u, l_count, is_decimal);
    return pp_make_u((uint64_t)uv, is_unsigned);
}

/* The evaluator is recursive (parentheses, unary operators, operands): a
 * limit keeps a pathological #if from overflowing the C stack. */
static int pp_enter(void) {
    if (pp_depth >= CW_MAX_PP_DEPTH || cw_stack_tight(CW_STACK_RESERVE)) {
        if (pp_depth < CW_MAX_PP_DEPTH) pp_depth = CW_MAX_PP_DEPTH;
        if (pp_depth == CW_MAX_PP_DEPTH) error_at("#if expression nested too deeply");
        pp_depth = CW_MAX_PP_DEPTH + 1;     /* report once */
        skip_to_eol();
        return 0;
    }
    pp_depth++;
    return 1;
}
static void pp_leave(void) { if (pp_depth <= CW_MAX_PP_DEPTH) pp_depth--; }

static PPVal pp_parse_macro_value(const char *text);

/* An identifier in a #if expression. Returns 1 with its value in *out, or
 * 0 with *mac set to a macro whose replacement text the caller evaluates.
 * Out of line so that the name buffers are gone again before the evaluator
 * recurses into that text. */
static CW_NOINLINE int pp_ident(PPVal *out, Symbol **mac) {
    char name[CW_MAX_IDENT + 1];
    int ni = 0;
    while (src_pos < src_len && is_ident_char((unsigned char)source[src_pos])) {
        if (ni < CW_MAX_IDENT) name[ni++] = source[src_pos];
        src_pos++;
    }
    name[ni] = 0;

    if (strcmp(name, "defined") == 0) {
        pp_skip_ws();
        int has_paren = 0;
        if (src_pos < src_len && source[src_pos] == '(') { has_paren = 1; src_pos++; }
        read_pp_name(name);
        if (!name[0])
            error_at("expected identifier after defined");
        if (has_paren) {
            pp_skip_ws();
            if (src_pos < src_len && source[src_pos] == ')') src_pos++;
            else error_at("expected ')' after defined(identifier)");
        }
        *out = pp_make_u((find_sym_kind(name, SYM_DEFINE) != NULL) ? 1 : 0, 0);
        return 1;
    }

    if (strcmp(name, "__LINE__") == 0)
        *out = pp_make_u((uint64_t)line_num, 0);
    else if (strcmp(name, "__COUNTER__") == 0)
        *out = pp_make_u((uint64_t)pp_predefined_counter++, 0);
    else if (strcmp(name, "__STDC__") == 0)
        *out = pp_make_u(1, 0);
    else if (strcmp(name, "__STDC_VERSION__") == 0)
        *out = pp_make_u(199901, 0);
    else if (strcmp(name, "__STDC_HOSTED__") == 0)
        *out = pp_make_u(0, 0);
    else {
        Symbol *m = find_sym_kind(name, SYM_DEFINE);
        if (m && HAS_MACRO_VAL(m) && !m->pp_active) {
            *mac = m;
            return 0;
        }
        *out = pp_make_u(0, 0);     /* undefined identifiers → 0 per C standard */
    }
    return 1;
}

static PPVal pp_primary(void) {
    pp_skip_ws();
    if (src_pos >= src_len || source[src_pos] == '\n') return pp_make_u(0, 0);

    /* Parenthesized expression */
    if (source[src_pos] == '(') {
        src_pos++;
        if (!pp_enter()) return pp_make_u(0, 0);
        PPVal val = pp_expr(0);
        pp_leave();
        pp_skip_ws();
        if (src_pos < src_len && source[src_pos] == ')') src_pos++;
        else if (pp_depth <= CW_MAX_PP_DEPTH)       /* not after "nested too deeply" */
            error_at("expected ')' in #if expression");
        return val;
    }

    /* Character literal: 'x' or '\n' */
    if (source[src_pos] == '\'') {
        src_pos++;
        long long val = 0;
        if (src_pos < src_len && source[src_pos] == '\'')
            error_at("empty character literal");
        if (src_pos < src_len && source[src_pos] == '\\') {
            src_pos++;
            val = pp_parse_char_escape();
        } else if (src_pos < src_len) {
            if (source[src_pos] == '\n')
                error_at("unterminated character literal");
            val = (unsigned char)source[src_pos++];
        } else {
            error_at("unterminated character literal");
        }
        if (src_pos < src_len && source[src_pos] == '\'') {
            src_pos++;
        } else if (src_pos >= src_len || source[src_pos] == '\n') {
            error_at("unterminated character literal");
        } else {
            while (src_pos < src_len && source[src_pos] != '\'' && source[src_pos] != '\n')
                src_pos++;
            if (src_pos < src_len && source[src_pos] == '\'') src_pos++;
            error_at("multi-character character literal not supported");
        }
        return pp_make_u((uint64_t)val, 0);
    }

    /* Integer literal (decimal, hex, octal) */
    if (isdigit((unsigned char)source[src_pos])) {
        char nbuf[64];
        int len = 0;
        int has_hex_digit = 0;
        if (source[src_pos] == '0' && src_pos + 1 < src_len &&
            (source[src_pos + 1] == 'x' || source[src_pos + 1] == 'X')) {
            nbuf[len++] = source[src_pos++];
            nbuf[len++] = source[src_pos++];
            while (src_pos < src_len && isxdigit((unsigned char)source[src_pos]) && len < 62) {
                nbuf[len++] = source[src_pos++];
                has_hex_digit = 1;
            }
        } else {
            while (src_pos < src_len && isdigit((unsigned char)source[src_pos]) && len < 62)
                nbuf[len++] = source[src_pos++];
        }
        nbuf[len] = 0;

        int is_hex = (nbuf[0] == '0' && (nbuf[1] == 'x' || nbuf[1] == 'X'));
        int is_octal = (nbuf[0] == '0' && !is_hex && nbuf[1] != '\0');
        if (is_hex && !has_hex_digit)
            error_at("invalid hex literal");
        if (is_octal) {
            for (int i = 1; nbuf[i]; i++) {
                if (nbuf[i] > '7')
                    error_at("invalid octal literal");
            }
        }

        int has_u = 0, l_count = 0;
        int u_count = 0;
        while (src_pos < src_len && (source[src_pos] == 'u' || source[src_pos] == 'U' ||
               source[src_pos] == 'l' || source[src_pos] == 'L')) {
            if (source[src_pos] == 'u' || source[src_pos] == 'U') {
                has_u = 1;
                u_count++;
                if (u_count > 1)
                    error_at("invalid integer suffix");
            } else {
                l_count++;
                if (l_count > 2)
                    error_at("invalid integer suffix");
            }
            src_pos++;
        }
        if (src_pos < src_len && is_ident_start((unsigned char)source[src_pos]))
            error_at("invalid integer suffix");
        unsigned long long uv = strtoull(nbuf, NULL, 0);
        int is_decimal = !(is_hex || is_octal);
        int is_unsigned = pp_classify_unsigned(uv, has_u, l_count, is_decimal);
        return pp_make_u((uint64_t)uv, is_unsigned);
    }

    /* Identifier: defined(), macro name, or unknown (→ 0) */
    if (isalpha((unsigned char)source[src_pos]) || source[src_pos] == '_') {
        PPVal v;
        Symbol *mac = NULL;
        if (pp_ident(&v, &mac)) return v;
        /* A macro: its replacement text is an expression of its own. One
         * that is already being evaluated is not expanded a second time
         * (C's rule for a macro that names itself), which pp_ident() sees
         * by the flag set here. */
        if (!pp_enter()) return pp_make_u(0, 0);
        mac->pp_active = 1;
        v = pp_parse_macro_value(mac->macro_val);
        mac->pp_active = 0;
        pp_leave();
        return v;
    }

    return pp_make_u(0, 0);
}

static PPVal pp_unary(void) {
    pp_skip_ws();
    if (src_pos >= src_len || source[src_pos] == '\n') return pp_make_u(0, 0);

    char op = source[src_pos];
    if (op == '!' || op == '~' || op == '-' || op == '+') {
        src_pos++;
        pp_skip_ws();
        if (src_pos >= src_len || source[src_pos] == '\n' || source[src_pos] == ')')
            error_at("expected operand after unary operator");
        if (!pp_enter()) return pp_make_u(0, 0);
        PPVal v = pp_unary();
        pp_leave();
        if (op == '!') return pp_make_u(!pp_truthy(v), 0);
        if (op == '~') return pp_make_u(~pp_as_u(v), v.is_unsigned);
        if (op == '-') return pp_make_u(0ULL - pp_as_u(v), v.is_unsigned);
        return v;
    }
    return pp_primary();
}

/* Operator precedence table (higher = tighter binding) */
static int pp_get_prec(void) {
    pp_skip_ws();
    if (src_pos >= src_len || source[src_pos] == '\n') return -1;
    char c = source[src_pos];
    char c2 = (src_pos + 1 < src_len) ? source[src_pos + 1] : 0;
    if (c == '|' && c2 == '|') return 1;
    if (c == '&' && c2 == '&') return 2;
    if (c == '|' && c2 != '|') return 3;
    if (c == '^')              return 4;
    if (c == '&' && c2 != '&') return 5;
    if (c == '=' && c2 == '=') return 6;
    if (c == '!' && c2 == '=') return 6;
    if (c == '<' && c2 == '<') return 8;
    if (c == '>' && c2 == '>') return 8;
    if (c == '<')              return 7;  /* < or <= */
    if (c == '>')              return 7;  /* > or >= */
    if (c == '+' || c == '-')  return 9;
    if (c == '*' || c == '/' || c == '%') return 10;
    return -1;
}

/* Read and consume the operator, return an ID */
#define PP_OP_OR     1
#define PP_OP_AND    2
#define PP_OP_BIT_OR 3
#define PP_OP_XOR    4
#define PP_OP_BIT_AND 5
#define PP_OP_EQ     6
#define PP_OP_NE     7
#define PP_OP_LT     8
#define PP_OP_GT     9
#define PP_OP_LE    10
#define PP_OP_GE    11
#define PP_OP_SHL   12
#define PP_OP_SHR   13
#define PP_OP_ADD   14
#define PP_OP_SUB   15
#define PP_OP_MUL   16
#define PP_OP_DIV   17
#define PP_OP_MOD   18

static int pp_read_op(void) {
    pp_skip_ws();
    char c = source[src_pos];
    char c2 = (src_pos + 1 < src_len) ? source[src_pos + 1] : 0;
    if (c == '|' && c2 == '|') { src_pos += 2; return PP_OP_OR; }
    if (c == '&' && c2 == '&') { src_pos += 2; return PP_OP_AND; }
    if (c == '|')              { src_pos += 1; return PP_OP_BIT_OR; }
    if (c == '^')              { src_pos += 1; return PP_OP_XOR; }
    if (c == '&')              { src_pos += 1; return PP_OP_BIT_AND; }
    if (c == '=' && c2 == '=') { src_pos += 2; return PP_OP_EQ; }
    if (c == '!' && c2 == '=') { src_pos += 2; return PP_OP_NE; }
    if (c == '<' && c2 == '<') { src_pos += 2; return PP_OP_SHL; }
    if (c == '>' && c2 == '>') { src_pos += 2; return PP_OP_SHR; }
    if (c == '<' && c2 == '=') { src_pos += 2; return PP_OP_LE; }
    if (c == '>' && c2 == '=') { src_pos += 2; return PP_OP_GE; }
    if (c == '<')              { src_pos += 1; return PP_OP_LT; }
    if (c == '>')              { src_pos += 1; return PP_OP_GT; }
    if (c == '+')              { src_pos += 1; return PP_OP_ADD; }
    if (c == '-')              { src_pos += 1; return PP_OP_SUB; }
    if (c == '*')              { src_pos += 1; return PP_OP_MUL; }
    if (c == '/')              { src_pos += 1; return PP_OP_DIV; }
    if (c == '%')              { src_pos += 1; return PP_OP_MOD; }
    return -1;
}

static PPVal pp_apply(int op, PPVal l, PPVal r) {
    int u = l.is_unsigned || r.is_unsigned;
    uint64_t lu = pp_as_u(l), ru = pp_as_u(r);
    int64_t ls = pp_as_s(l), rs = pp_as_s(r);
    switch (op) {
    case PP_OP_OR:      return pp_make_u(pp_truthy(l) || pp_truthy(r), 0);
    case PP_OP_AND:     return pp_make_u(pp_truthy(l) && pp_truthy(r), 0);
    case PP_OP_BIT_OR:  return pp_make_u(lu | ru, u);
    case PP_OP_XOR:     return pp_make_u(lu ^ ru, u);
    case PP_OP_BIT_AND: return pp_make_u(lu & ru, u);
    case PP_OP_EQ:      return pp_make_u(u ? (lu == ru) : (ls == rs), 0);
    case PP_OP_NE:      return pp_make_u(u ? (lu != ru) : (ls != rs), 0);
    case PP_OP_LT:      return pp_make_u(u ? (lu < ru) : (ls < rs), 0);
    case PP_OP_GT:      return pp_make_u(u ? (lu > ru) : (ls > rs), 0);
    case PP_OP_LE:      return pp_make_u(u ? (lu <= ru) : (ls <= rs), 0);
    case PP_OP_GE:      return pp_make_u(u ? (lu >= ru) : (ls >= rs), 0);
    case PP_OP_SHL:     return pp_make_u(lu << (ru & 63ULL), u);
    case PP_OP_SHR:     return pp_make_u(u ? (lu >> (ru & 63ULL)) : (uint64_t)(ls >> (ru & 63ULL)), u);
    case PP_OP_ADD:     return pp_make_u(lu + ru, u);
    case PP_OP_SUB:     return pp_make_u(lu - ru, u);
    case PP_OP_MUL:     return pp_make_u(lu * ru, u);
    case PP_OP_DIV:
        if (!ru) return pp_make_u(0, 0);
        if (u) return pp_make_u(lu / ru, 1);
        if (ls == LLONG_MIN && rs == -1) return pp_make_u((uint64_t)LLONG_MIN, 0);
        return pp_make_u((uint64_t)(ls / rs), 0);
    case PP_OP_MOD:
        if (!ru) return pp_make_u(0, 0);
        if (u) return pp_make_u(lu % ru, 1);
        if (ls == LLONG_MIN && rs == -1) return pp_make_u(0, 0);
        return pp_make_u((uint64_t)(ls % rs), 0);
    default:            return pp_make_u(0, 0);
    }
}

static PPVal pp_expr(int min_prec) {
    PPVal left = pp_unary();
    for (;;) {
        int prec = pp_get_prec();
        if (prec < min_prec) break;
        int op = pp_read_op();
        if (op < 0) break;
        pp_skip_ws();
        if (src_pos >= src_len || source[src_pos] == '\n' || source[src_pos] == ')')
            error_at("expected operand after operator in #if expression");
        if (!pp_enter()) break;
        PPVal right = pp_expr(prec + 1);
        pp_leave();
        left = pp_apply(op, left, right);
    }
    return left;
}

/* Evaluate the rest of the current line as a #if expression */
static PPVal pp_eval_if(void) {
    pp_depth = 0;
    pp_skip_ws();
    if (src_pos >= src_len || source[src_pos] == '\n')
        error_at("missing #if expression");
    PPVal v = pp_expr(0);
    pp_skip_ws();
    if (src_pos < src_len && source[src_pos] != '\n')
        error_at("invalid #if expression");
    return v;
}

/* #include. <name> is compiler-internal: <conez_api.h> registers the ConeZ
 * host-API imports, and <stdint.h>, <stdbool.h> and every other
 * angle-bracket header are ignored (their types are built in); no file is
 * opened. "name" is a real user file: it is read and becomes the text being
 * lexed until its end (see the input stack in lexer.c). */
static CW_NOINLINE void pp_include(void) {
    pp_skip_ws();
    if (src_pos < src_len && source[src_pos] == '<') {
        int st = ++src_pos;
        while (src_pos < src_len && source[src_pos] != '>' && source[src_pos] != '\n') src_pos++;
        if (src_pos - st == 11 && memcmp(source + st, "conez_api.h", 11) == 0)
            register_api_imports();
        skip_to_eol();
        return;
    }
    if (src_pos >= src_len || source[src_pos] != '"') {
        /* Malformed #include (no < or ") — just consume the line. */
        skip_to_eol();
        return;
    }
    int st = ++src_pos;
    while (src_pos < src_len && source[src_pos] != '"' && source[src_pos] != '\n') src_pos++;
    int fnl = src_pos - st;

    /* The name is relative to the directory of the including file, or to
     * the current directory if that is unknown. (Built on the heap: this
     * can run at the bottom of the parser's recursion, where a path buffer
     * on the stack is what the device has least of.) */
    int dlen = 0;
    if (src_file) {
        const char *slash = strrchr(src_file, '/');
        if (slash) dlen = (int)(slash - src_file + 1);
    }
    if (fnl <= 0 || fnl > 255 || dlen > 255) {
        skip_to_eol();
        error_at("#include: file name missing or too long");
        return;
    }
    char *hfile = (char *)cw_malloc((size_t)(dlen + fnl + 1));
    if (dlen) memcpy(hfile, src_file, (size_t)dlen);
    memcpy(hfile + dlen, source + st, (size_t)fnl);
    hfile[dlen + fnl] = 0;
    skip_to_eol();  /* the including file continues after this line */

    /* A file that includes itself, directly or through others, would never
     * end: the depth limit catches it. */
    if (cw_input_include_depth() >= CW_MAX_INCLUDE_DEPTH) {
        error_fmt("#include nested too deeply (limit %d) at \"%s\": does a header include itself?",
                  CW_MAX_INCLUDE_DEPTH, hfile + dlen);
        cw_free(hfile);
        return;
    }
    /* Opening and reading a file takes more stack than anything else the
     * compiler does. */
    if (cw_stack_tight(CW_STACK_RESERVE_INCLUDE)) {
        error_fmt("#include \"%s\": not enough stack left at this nesting depth "
                  "(move the #include out of the nested code)", hfile + dlen);
        cw_free(hfile);
        return;
    }

    FILE *hf = fopen(hfile, "rb");
    if (!hf) {
        error_fmt("cannot open header file '%s'", hfile);
        cw_free(hfile);
        return;
    }
    long hsz = -1;
    if (fseek(hf, 0, SEEK_END) == 0) hsz = ftell(hf);
    if (hsz < 0 || hsz > 0x100000 || fseek(hf, 0, SEEK_SET) != 0) {
        fclose(hf);
        error_fmt("cannot read header file '%s'", hfile);
        cw_free(hfile);
        return;
    }
    char *hdata = (char *)malloc((size_t)hsz + 2);
    if (!hdata || (hsz > 0 && (long)fread(hdata, 1, (size_t)hsz, hf) != hsz)) {
        fclose(hf);
        free(hdata);
        error_fmt("cannot read header file '%s'", hfile);
        cw_free(hfile);
        return;
    }
    fclose(hf);
    /* Ensure trailing newline so the final line parses cleanly. */
    hdata[hsz] = '\n';
    hdata[hsz + 1] = 0;

    cw_scan_addr_taken(hdata, (int)hsz);
    if (!cw_input_push_include(hdata, (int)hsz + 1, hfile)) {
        error_fmt("#include nested too deeply at \"%s\"", hfile + dlen);
        free(hdata);
        cw_free(hfile);
    }
}

int preproc_line(void) {
    /* We're at '#', check if it's at the start of a logical line */
    src_pos++; /* skip '#' */

    char directive[32];
    read_pp_word(directive, sizeof(directive));

    /* Handle skip mode (any level is skipping) */
    if (preproc_skipping()) {
        /* Check if skip is due to outer levels (not just current) */
        int outer_skip = 0;
        for (int i = 0; i < ifdef_depth - 1; i++)
            if (ifdef_skip[i]) { outer_skip = 1; break; }

        if (strcmp(directive, "ifdef") == 0 || strcmp(directive, "ifndef") == 0 ||
            strcmp(directive, "if") == 0) {
            /* Nested #if in skipped section — push another skip level */
            if (ifdef_depth >= MAX_IFDEF_DEPTH) {
                ifdef_overflow++;
            } else {
                ifdef_skip[ifdef_depth] = 1;
                ifdef_taken[ifdef_depth] = 0;
                ifdef_had_else[ifdef_depth] = 0;
                ifdef_depth++;
            }
        } else if (strcmp(directive, "elif") == 0) {
            if (ifdef_depth > 0 && !outer_skip) {
                if (ifdef_had_else[ifdef_depth - 1])
                    error_at("#elif after #else");
                if (!ifdef_taken[ifdef_depth - 1]) {
                    PPVal val = pp_eval_if();
                    if (pp_truthy(val)) {
                        ifdef_skip[ifdef_depth - 1] = 0;
                        ifdef_taken[ifdef_depth - 1] = 1;
                    }
                } else {
                    ifdef_skip[ifdef_depth - 1] = 1;
                }
            }
        } else if (strcmp(directive, "else") == 0) {
            if (ifdef_depth > 0 && !outer_skip) {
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
            if (ifdef_overflow > 0) ifdef_overflow--;
            else if (ifdef_depth > 0) ifdef_depth--;
        }
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "include") == 0) {
        pp_include();
        return 1;
    }

    if (strcmp(directive, "define") == 0) {
        char name[CW_MAX_IDENT + 1];
        read_pp_name(name);
        if (!name[0]) {
            error_at("#define needs a macro name");
            skip_to_eol();
            return 1;
        }
        /* Check for function-like macro — skip if '(' follows immediately */
        if (src_pos < src_len && source[src_pos] == '(') {
            /* Function-like macro — skip the whole thing */
            skip_to_eol();
            return 1;
        }
        char *value = (char *)cw_hold(read_pp_value());
        /* the replacement text may contain &name */
        cw_scan_addr_taken(value, (int)strlen(value));

        Symbol *sym = find_sym_kind(name, SYM_DEFINE);
        if (!sym) {
            /* reuse the slot of an #undef'd macro before taking a new one */
            for (int i = 0; i < nsym && !sym; i++)
                if (syms[i].kind == SYM_DEAD) sym = &syms[i];
            if (sym) {
                sym->kind = SYM_DEFINE;
                sym->name = (char *)cw_malloc(strlen(name) + 1);
                strcpy(sym->name, name);
                sym->name_owned = 1;
            } else {
                sym = add_sym(name, SYM_DEFINE, CT_INT);
            }
            sym->scope = 0;
        }
        set_macro_val(sym, value);
        cw_unhold(value);
        cw_free(value);
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "undef") == 0) {
        char name[CW_MAX_IDENT + 1];
        read_pp_name(name);
        Symbol *existing = find_sym_kind(name, SYM_DEFINE);
        if (existing) {
            /* The slot stays where it is (the parser may hold pointers to
             * its neighbours) and is reused by a later #define. */
            cw_sym_release(existing);
            existing->kind = SYM_DEAD;
            existing->scope = 0;
        }
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "ifdef") == 0) {
        char name[CW_MAX_IDENT + 1];
        read_pp_name(name);
        int defined = (find_sym_kind(name, SYM_DEFINE) != NULL);
        if (ifdef_depth >= MAX_IFDEF_DEPTH) {
            error_at("#ifdef too deeply nested");
            ifdef_overflow++;
        } else {
            ifdef_skip[ifdef_depth] = !defined;
            ifdef_taken[ifdef_depth] = defined;
            ifdef_had_else[ifdef_depth] = 0;
            ifdef_depth++;
        }
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "ifndef") == 0) {
        char name[CW_MAX_IDENT + 1];
        read_pp_name(name);
        int defined = (find_sym_kind(name, SYM_DEFINE) != NULL);
        if (ifdef_depth >= MAX_IFDEF_DEPTH) {
            error_at("#ifndef too deeply nested");
            ifdef_overflow++;
        } else {
            ifdef_skip[ifdef_depth] = defined;
            ifdef_taken[ifdef_depth] = !defined;
            ifdef_had_else[ifdef_depth] = 0;
            ifdef_depth++;
        }
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "if") == 0) {
        PPVal val = pp_eval_if();

        if (ifdef_depth >= MAX_IFDEF_DEPTH) {
            error_at("#if too deeply nested");
            ifdef_overflow++;
        } else {
            ifdef_skip[ifdef_depth] = !pp_truthy(val);
            ifdef_taken[ifdef_depth] = pp_truthy(val);
            ifdef_had_else[ifdef_depth] = 0;
            ifdef_depth++;
        }
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "elif") == 0) {
        if (ifdef_depth > 0) {
            if (ifdef_had_else[ifdef_depth - 1])
                error_at("#elif after #else");
            /* We're in normal mode = current branch is active.
             * Mark as taken and start skipping. */
            ifdef_taken[ifdef_depth - 1] = 1;
            ifdef_skip[ifdef_depth - 1] = 1;
        } else {
            error_at("#elif without matching #if");
        }
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "else") == 0) {
        if (ifdef_depth > 0) {
            if (ifdef_had_else[ifdef_depth - 1])
                error_at("#else after #else");
            ifdef_had_else[ifdef_depth - 1] = 1;
            if (ifdef_taken[ifdef_depth - 1]) {
                ifdef_skip[ifdef_depth - 1] = 1;
            } else {
                ifdef_skip[ifdef_depth - 1] = 0;
                ifdef_taken[ifdef_depth - 1] = 1;
            }
        } else {
            error_at("#else without matching #if/#ifdef");
        }
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "endif") == 0) {
        if (ifdef_overflow > 0) ifdef_overflow--;
        else if (ifdef_depth > 0) ifdef_depth--;
        else error_at("#endif without matching #if/#ifdef");
        skip_to_eol();
        return 1;
    }

    if (strcmp(directive, "error") == 0) {
        char *msg = read_pp_value();
        error_fmt("#error %.200s", msg);
        cw_free(msg);
        return 1;
    }

    if (strcmp(directive, "warning") == 0) {
        char *msg = read_pp_value();
        warn_fmt("#warning %.200s", msg);
        cw_free(msg);
        return 1;
    }

    /* Unknown directive — skip */
    skip_to_eol();
    return 1;
}
