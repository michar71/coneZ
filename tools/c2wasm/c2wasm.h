/*
 * c2wasm.h — shared types, constants, and inline helpers for C-to-WASM compiler
 */
#ifndef C2WASM_H
#define C2WASM_H

#define C2WASM_VERSION_MAJOR 0
#define C2WASM_VERSION_MINOR 1
#define CONEZ_API_VERSION    0

#ifndef BUILD_NUMBER
#define BUILD_NUMBER 0
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <time.h>
#include <locale.h>

/* System headers go above this line: in the embedded build the platform
 * header defines plain words (source, tok, expr, accept, ...) as prefixed
 * names, and the firmware and the simulator compile every file of the
 * compiler as one, so a header any file reads later would see them. */
#include "c2wasm_platform.h"

/* ================================================================
 *  Byte Buffer
 * ================================================================ */

typedef struct { uint8_t *data; int len, cap; } Buf;

void buf_init(Buf *b);
void buf_grow(Buf *b, int need);
void buf_byte(Buf *b, uint8_t v);
void buf_bytes(Buf *b, const void *p, int n);
void buf_free(Buf *b);
void buf_uleb(Buf *b, uint32_t v);
void buf_sleb(Buf *b, int32_t v);
void buf_sleb64(Buf *b, int64_t v);
void buf_f32(Buf *b, float v);
void buf_f64(Buf *b, double v);
void buf_str(Buf *b, const char *s);
void buf_section(Buf *out, int id, Buf *content);

/* ================================================================
 *  WASM Opcodes & Types
 * ================================================================ */

#define OP_UNREACHABLE   0x00
#define OP_NOP           0x01
#define OP_BLOCK         0x02
#define OP_LOOP          0x03
#define OP_IF            0x04
#define OP_ELSE          0x05
#define OP_END           0x0B
#define OP_BR            0x0C
#define OP_BR_IF         0x0D
#define OP_RETURN        0x0F
#define OP_CALL          0x10
#define OP_DROP          0x1A
#define OP_SELECT        0x1B
#define OP_LOCAL_GET     0x20
#define OP_LOCAL_SET     0x21
#define OP_LOCAL_TEE     0x22
#define OP_GLOBAL_GET    0x23
#define OP_GLOBAL_SET    0x24

#define OP_I32_LOAD      0x28
#define OP_I64_LOAD      0x29
#define OP_F32_LOAD      0x2A
#define OP_F64_LOAD      0x2B
#define OP_I32_LOAD8_S   0x2C
#define OP_I32_LOAD8_U   0x2D
#define OP_I32_LOAD16_S  0x2E
#define OP_I32_LOAD16_U  0x2F
#define OP_I32_STORE     0x36
#define OP_I64_STORE     0x37
#define OP_F32_STORE     0x38
#define OP_F64_STORE     0x39
#define OP_I32_STORE8    0x3A
#define OP_I32_STORE16   0x3B

#define OP_I32_CONST     0x41
#define OP_I64_CONST     0x42
#define OP_F32_CONST     0x43
#define OP_F64_CONST     0x44

#define OP_I32_EQZ       0x45
#define OP_I32_EQ        0x46
#define OP_I32_NE        0x47
#define OP_I32_LT_S      0x48
#define OP_I32_LT_U      0x49
#define OP_I32_GT_S      0x4A
#define OP_I32_GT_U      0x4B
#define OP_I32_LE_S      0x4C
#define OP_I32_LE_U      0x4D
#define OP_I32_GE_S      0x4E
#define OP_I32_GE_U      0x4F

#define OP_I64_EQZ       0x50
#define OP_I64_EQ        0x51
#define OP_I64_NE        0x52
#define OP_I64_LT_S      0x53
#define OP_I64_LT_U      0x54
#define OP_I64_GT_S      0x55
#define OP_I64_GT_U      0x56
#define OP_I64_LE_S      0x57
#define OP_I64_LE_U      0x58
#define OP_I64_GE_S      0x59
#define OP_I64_GE_U      0x5A

#define OP_F32_EQ        0x5B
#define OP_F32_NE        0x5C
#define OP_F32_LT        0x5D
#define OP_F32_GT        0x5E
#define OP_F32_LE        0x5F
#define OP_F32_GE        0x60

#define OP_F64_EQ        0x61
#define OP_F64_NE        0x62
#define OP_F64_LT        0x63
#define OP_F64_GT        0x64
#define OP_F64_LE        0x65
#define OP_F64_GE        0x66

#define OP_I32_ADD       0x6A
#define OP_I32_SUB       0x6B
#define OP_I32_MUL       0x6C
#define OP_I32_DIV_S     0x6D
#define OP_I32_DIV_U     0x6E
#define OP_I32_REM_S     0x6F
#define OP_I32_REM_U     0x70
#define OP_I32_AND       0x71
#define OP_I32_OR        0x72
#define OP_I32_XOR       0x73
#define OP_I32_SHL       0x74
#define OP_I32_SHR_S     0x75
#define OP_I32_SHR_U     0x76

#define OP_I64_ADD       0x7C
#define OP_I64_SUB       0x7D
#define OP_I64_MUL       0x7E
#define OP_I64_DIV_S     0x7F
#define OP_I64_DIV_U     0x80
#define OP_I64_REM_S     0x81
#define OP_I64_REM_U     0x82
#define OP_I64_AND       0x83
#define OP_I64_OR        0x84
#define OP_I64_XOR       0x85
#define OP_I64_SHL       0x86
#define OP_I64_SHR_S     0x87
#define OP_I64_SHR_U     0x88

#define OP_F32_ABS       0x8B
#define OP_F32_NEG       0x8C
#define OP_F32_CEIL      0x8D
#define OP_F32_FLOOR     0x8E
#define OP_F32_TRUNC     0x8F
#define OP_F32_SQRT      0x91
#define OP_F32_ADD       0x92
#define OP_F32_SUB       0x93
#define OP_F32_MUL       0x94
#define OP_F32_DIV       0x95
#define OP_F32_MIN       0x96
#define OP_F32_MAX       0x97

#define OP_F64_ABS       0x99
#define OP_F64_NEG       0x9A
#define OP_F64_CEIL      0x9B
#define OP_F64_FLOOR     0x9C
#define OP_F64_TRUNC     0x9D
#define OP_F64_SQRT      0x9F
#define OP_F64_ADD       0xA0
#define OP_F64_SUB       0xA1
#define OP_F64_MUL       0xA2
#define OP_F64_DIV       0xA3
#define OP_F64_MIN       0xA4
#define OP_F64_MAX       0xA5

#define OP_I32_WRAP_I64      0xA7
#define OP_I32_TRUNC_F32_S   0xA8
#define OP_I32_TRUNC_F32_U   0xA9
#define OP_I32_TRUNC_F64_S   0xAA
#define OP_I32_TRUNC_F64_U   0xAB
#define OP_I64_EXTEND_I32_S  0xAC
#define OP_I64_EXTEND_I32_U  0xAD
#define OP_I64_TRUNC_F32_S   0xAE
#define OP_I64_TRUNC_F32_U   0xAF
#define OP_I64_TRUNC_F64_S   0xB0
#define OP_I64_TRUNC_F64_U   0xB1
#define OP_F32_CONVERT_I32_S 0xB2
#define OP_F32_CONVERT_I32_U 0xB3
#define OP_F32_CONVERT_I64_S 0xB4
#define OP_F32_CONVERT_I64_U 0xB5
#define OP_F32_DEMOTE_F64    0xB6
#define OP_F64_CONVERT_I32_S 0xB7
#define OP_F64_CONVERT_I32_U 0xB8
#define OP_F64_CONVERT_I64_S 0xB9
#define OP_F64_CONVERT_I64_U 0xBA
#define OP_F64_PROMOTE_F32   0xBB

#define WASM_I32  0x7F
#define WASM_I64  0x7E
#define WASM_F32  0x7D
#define WASM_F64  0x7C
#define WASM_VOID 0x40

/* ================================================================
 *  Import Table
 * ================================================================ */

typedef struct {
    const char *name;
    int np; uint8_t p[8];
    int nr; uint8_t r[2];
} ImportDef;

enum {
    IMP_DELAY_MS, IMP_MILLIS, IMP_GET_PARAM, IMP_SET_PARAM, IMP_SHOULD_STOP,
    IMP_LED_SET_PIXEL, IMP_LED_FILL, IMP_LED_SHOW, IMP_LED_COUNT,
    IMP_LED_GAMMA8, IMP_LED_SET_GAMMA,
    IMP_LED_SET_BUFFER, IMP_LED_SHIFT, IMP_LED_ROTATE, IMP_LED_REVERSE,
    IMP_LED_SET_PIXEL_HSV, IMP_LED_FILL_HSV, IMP_HSV_TO_RGB, IMP_RGB_TO_HSV,
    IMP_HOST_PRINTF, IMP_PRINT_I32, IMP_PRINT_F32, IMP_PRINT_STR,
    IMP_GPS_VALID, IMP_HAS_ORIGIN, IMP_ORIGIN_DIST, IMP_ORIGIN_BEARING,
    IMP_GET_LAT, IMP_GET_LON, IMP_GET_ALT, IMP_GET_SPEED, IMP_GET_DIR,
    IMP_GET_SECOND, IMP_GET_MINUTE, IMP_GET_HOUR,
    IMP_GET_DAY, IMP_GET_MONTH, IMP_GET_YEAR,
    IMP_GET_DAY_OF_WEEK, IMP_GET_DAY_OF_YEAR, IMP_GET_IS_LEAP_YEAR,
    IMP_TIME_VALID,
    IMP_IMU_VALID, IMP_GET_PITCH, IMP_GET_ROLL, IMP_GET_YAW,
    IMP_GET_ACC_X, IMP_GET_ACC_Y, IMP_GET_ACC_Z,
    IMP_GET_TEMP, IMP_GET_HUMIDITY, IMP_GET_BRIGHTNESS,
    IMP_RANDOM_INT,
    IMP_SINF, IMP_COSF, IMP_ATAN2F, IMP_POWF,
    IMP_LUT_LOAD, IMP_LUT_SAVE, IMP_LUT_CHECK, IMP_LUT_GET, IMP_LUT_SET, IMP_LUT_SIZE,
    IMP_WAIT_PPS, IMP_WAIT_PARAM,
    IMP_CUE_PLAYING, IMP_CUE_ELAPSED,
    IMP_GET_BAT_VOLTAGE, IMP_GET_SOLAR_VOLTAGE,
    IMP_GET_SUNRISE, IMP_GET_SUNSET, IMP_SUN_VALID, IMP_IS_DAYLIGHT,
    IMP_PIN_SET, IMP_PIN_CLEAR, IMP_PIN_READ, IMP_ANALOG_READ,
    IMP_GPS_PRESENT, IMP_IMU_PRESENT,
    IMP_GET_BATTERY_PERCENTAGE, IMP_GET_BATTERY_RUNTIME,
    IMP_GET_SUN_AZIMUTH, IMP_GET_SUN_ELEVATION,
    IMP_FMODF, IMP_TANF, IMP_EXPF, IMP_LOGF, IMP_LOG2F,
    IMP_ASINF, IMP_ACOSF, IMP_ATANF,
    IMP_GET_ORIGIN_LAT, IMP_GET_ORIGIN_LON,
    IMP_FILE_OPEN, IMP_FILE_CLOSE, IMP_FILE_READ, IMP_FILE_WRITE,
    IMP_FILE_SIZE, IMP_FILE_SEEK, IMP_FILE_TELL, IMP_FILE_EOF,
    IMP_FILE_TRUNCATE, IMP_FILE_FLUSH,
    IMP_FILE_READLN, IMP_FILE_READLN_STR, IMP_FILE_WRITELN,
    IMP_FILE_STAT, IMP_FILE_DELETE, IMP_FILE_RENAME,
    IMP_FILE_MKDIR, IMP_FILE_RMDIR,
    IMP_DIR_OPEN, IMP_DIR_READ, IMP_DIR_CLOSE,
    IMP_GET_EPOCH_MS, IMP_GET_UPTIME_MS, IMP_GET_LAST_COMM_MS,
    IMP_PRINT_I64, IMP_PRINT_F64,
    IMP_HOST_SNPRINTF,
    IMP_SIN, IMP_COS, IMP_TAN, IMP_ASIN, IMP_ACOS, IMP_ATAN,
    IMP_ATAN2, IMP_POW, IMP_EXP, IMP_LOG, IMP_LOG2, IMP_FMOD,
    IMP_LERP, IMP_LARP, IMP_LARPF,
    IMP_MALLOC, IMP_FREE, IMP_CALLOC, IMP_REALLOC,
    IMP_INFLATE_FILE, IMP_INFLATE_FILE_TO_MEM, IMP_INFLATE_MEM,
    IMP_DEFLATE_FILE, IMP_DEFLATE_MEM_TO_FILE, IMP_DEFLATE_MEM,
    IMP_MILLIS64, IMP_HOST_SSCANF,
    IMP_COUNT
};

extern const ImportDef imp_defs[IMP_COUNT];
extern uint8_t imp_used[IMP_COUNT];

/* ================================================================
 *  C Type System
 * ================================================================ */

typedef enum {
    CT_VOID = 0,
    CT_CHAR,       /* signed char — i32, 1-byte load/store */
    CT_UCHAR,      /* unsigned char — i32, 1-byte load/store (zero-extend) */
    CT_INT,        /* i32 */
    CT_LONG_LONG,  /* i64 */
    CT_FLOAT,      /* f32 */
    CT_DOUBLE,     /* f64 */
    CT_CONST_STR,  /* pointer to string literal (i32) */
    CT_UINT,       /* unsigned i32 */
    CT_ULONG_LONG, /* unsigned i64 */
    CT_STRUCT,     /* struct instance — size/layout via struct_id in TypeInfo */
    CT_SHORT,      /* short / int16_t — i32, 2-byte load/store (sign-extend) */
    CT_USHORT,     /* unsigned short / uint16_t — i32, 2-byte load/store (zero-extend) */
} CType;

/* Extended type information for pointers and arrays */
#define MAX_TYPE_DEPTH 4  /* Max pointer/array nesting depth */

typedef enum {
    TYPE_BASE,
    TYPE_POINTER,
    TYPE_ARRAY
} TypeKind;

/* Kept small (16 bytes): one of these is in every symbol and struct field,
 * and several are live in each frame of the recursive expression parser,
 * which on the device runs on an 8 KB task stack. */
typedef struct {
    uint8_t kinds[MAX_TYPE_DEPTH];  /* TypeKind, outermost first */
    int16_t sizes[MAX_TYPE_DEPTH];  /* For arrays: element count (at most CW_MAX_OBJECT), -1 for pointers */
    uint8_t base;                   /* CType */
    int8_t depth;                   /* Total depth of pointer/array nesting */
    int16_t struct_id;              /* index into struct_types[] when base == CT_STRUCT, else -1 */
} TypeInfo;

/* Type constructors */
TypeInfo type_base(CType ct);
TypeInfo type_base_struct(int struct_id);
TypeInfo type_pointer(TypeInfo base);
TypeInfo type_array(TypeInfo base, int size);
TypeInfo type_decay(TypeInfo t);  /* array -> pointer */

/* Type predicates */
int type_is_pointer(TypeInfo t);
int type_is_array(TypeInfo t);
int type_is_scalar(TypeInfo t);
int type_is_struct(TypeInfo t);         /* plain struct instance (not ptr/array) */
int type_is_struct_ptr(TypeInfo t);     /* pointer to struct */
CType type_base_ctype(TypeInfo t);
int type_element_size(TypeInfo t);  /* Size of element when dereferenced */
int type_sizeof(TypeInfo t);        /* Total size of type */

/* ---- Struct type registry ---- */

#ifdef C2WASM_EMBEDDED
#define MAX_STRUCT_TYPES   8
#define MAX_STRUCT_FIELDS  8
#else
#define MAX_STRUCT_TYPES   64
#define MAX_STRUCT_FIELDS  32
#endif

typedef struct {
    char name[32];
    TypeInfo type;
    int offset;
} StructField;

typedef struct {
    char tag[32];        /* struct tag name, "" for anonymous (not supported yet) */
    int nfields;
    int size;            /* total size in bytes, rounded to 4 */
    int complete;        /* 1 once body has been parsed */
    StructField fields[MAX_STRUCT_FIELDS];
} StructType;

#ifdef C2WASM_EMBEDDED
extern StructType *struct_types;
#else
extern StructType struct_types[MAX_STRUCT_TYPES];
#endif
extern int n_struct_types;

int struct_find(const char *tag);         /* -1 if not found */
int struct_register(const char *tag);     /* create incomplete, or return existing */
int struct_add_field(int sid, const char *name, TypeInfo t);
int struct_find_field(int sid, const char *name);  /* field index, -1 if missing */

/* ================================================================
 *  Limits
 * ================================================================ */

#ifdef C2WASM_EMBEDDED
#define MAX_SYMS     256
#define MAX_FUNCS    16
#define MAX_CTRL     32
#define MAX_STRINGS  4096
#define CW_MAX_LOCALS  64
#define CW_MAX_FIXUPS  128
/* Nesting limits: the parser is recursive, and a program nested deeper
 * than this stops the compile with an error. On the device the compiler
 * runs on the shell task's 8 KB stack and these alone would not be enough
 * (a level of nesting costs between 100 and 400 bytes depending on what it
 * is): there the stack itself is checked as well, see CW_STACK_RESERVE. */
#define CW_MAX_EXPR_DEPTH   24      /* 12 levels of parentheses or nested calls */
#define CW_MAX_STMT_DEPTH   40      /* a loop or if with a braced body is two levels */
#define CW_MAX_PP_DEPTH     16
#define CW_MAX_MACRO_EXPANSIONS 100000
#else
#define MAX_SYMS     512
#define MAX_FUNCS    64
#define MAX_CTRL     64
#define MAX_STRINGS  16384
#define CW_MAX_LOCALS  256
#define CW_MAX_FIXUPS  1024
#define CW_MAX_EXPR_DEPTH   200
#define CW_MAX_STMT_DEPTH   200
#define CW_MAX_PP_DEPTH     200
#define CW_MAX_MACRO_EXPANSIONS 4000000
#endif
#define FMT_BUF_ADDR 0xF000
/* A compile stops after this many errors (as clang does by default): a
 * binary file, or one stray character repeated, would otherwise give one
 * message per byte. */
#define CW_MAX_ERRORS 20

/* What the device's WASM runtime takes. wasm3 compiles a function with
 * fixed tables: d_m3MaxFunctionStackHeight entries (parameters, locals,
 * operands) and twice as many value slots, and it refuses a function that
 * needs more ("compiling function overran its stack height limit" on the
 * console, when the function is first called). The assembler works out an
 * upper bound for each function and stops with an error instead of writing
 * such a module: see m3_check() in assemble.c.
 *
 * These two must be the firmware's numbers (firmware/lib/wasm3/src/
 * m3_config_platforms.h). The firmware build checks that they are, in
 * firmware/src/wasm/c2wasm_embed.c; the standalone compiler and the
 * simulator cannot, they have only this. */
#ifndef CW_M3_STACK_HEIGHT
#define CW_M3_STACK_HEIGHT  128     /* d_m3MaxFunctionStackHeight */
#endif
#ifndef CW_M3_CONST_TABLE
#define CW_M3_CONST_TABLE   64      /* d_m3MaxConstantTableSize */
#endif

/* Longest identifier. Longer ones are an error in the lexer, so a name is
 * never stored or compared in a shortened form. */
#define CW_MAX_IDENT  63
/* Size of the token text buffers (string literals, identifiers). */
#define TOK_SVAL_MAX  1024

/* Linear-memory layout (see "Memory Layout" in documentation/c2wasm.txt):
 *   [0 .. CW_DATA_BASE)      reserved, so no object has address 0 (NULL)
 *   [CW_DATA_BASE .. data)   global arrays and structs, globals whose address
 *                            is taken, static locals, string literals
 *   [.. frames)              frames of functions that are not recursive
 *   [.. stack)               stack for the frames of recursive functions
 *   [heap ..)                _heap_ptr: the host allocator starts here
 * Everything up to the heap must stay below CW_MEM_LIMIT. (File-scope
 * scalars whose address is never taken are wasm globals, not memory.) */
#define CW_DATA_BASE        8
#define CW_MEM_LIMIT        0x7000
/* Largest single object (array, struct, frame). */
#define CW_MAX_OBJECT       0x6000
/* The stack for the frames of recursive functions: room for this many
 * activations of all of them together... */
#define CW_RECURSION_DEPTH 64
#define CW_STACK_MIN  1024        /* ...but at least this many bytes */
#define CW_STACK_MAX  4096        /* ...and at most this (always room for two) */

/* Stack the recursive parser must still have at each nesting step when the
 * host has told it where the stack ends (cw_stack_floor, see
 * c2wasm_platform.h). It covers what runs below such a step without a
 * check of its own: the non-recursive part of the parser, the lexer and
 * preprocessor, formatting a message, the allocator, an interrupt frame.
 * Derived from the frame sizes in the firmware ELF; see
 * documentation/c2wasm.txt, "Compiling on the device". */
#define CW_STACK_RESERVE          3072
#define CW_STACK_RESERVE_INCLUDE  3584   /* ...and to open and read an #include file */

#define CW_MAX_STRUCT_NEST 4      /* struct definitions inside struct definitions */
#define CW_MAX_INCLUDE_DEPTH 8    /* #include files open at once */
#define CW_MAX_INPUT_DEPTH   32   /* those plus macro expansions in progress */

/* ================================================================
 *  Symbol Table
 * ================================================================ */

typedef enum {
    SYM_GLOBAL,    /* global variable */
    SYM_LOCAL,     /* function-local variable (including static locals) */
    SYM_FUNC,      /* user-defined function */
    SYM_IMPORT,    /* ConeZ API import */
    SYM_DEFINE,    /* #define macro */
    SYM_DEAD,      /* #undef'd macro: free slot, reused by the next #define */
} SymKind;

/* Where a variable lives. */
enum {
    ST_NONE = 0,
    ST_LOCAL,      /* wasm local `idx` */
    ST_GLOBAL,     /* wasm global `idx`: a file-scope scalar whose address is never taken */
    ST_ABS,        /* linear memory at address mem_off (globals, static locals) */
    ST_FRAME,      /* linear memory at frame base + mem_off (arrays, structs,
                      and scalars whose address is taken) */
};

typedef struct {
    char *name;         /* heap copy, or a string constant when !name_owned */
    char *macro_val;    /* SYM_DEFINE: replacement text (heap), NULL if empty */
    SymKind kind;
    CType ctype;        /* functions: return type. Variables: the type of the
                           value on the wasm stack -- CT_INT for pointers and
                           arrays (an address), CT_STRUCT for struct values */
    TypeInfo type_info; /* full type (functions: the return type) */
    int idx;            /* wasm local index (ST_LOCAL) / function index */
    int imp_id;         /* IMP_xxx for imports, -1 otherwise */
    int scope;          /* scope depth (0=global) */
    int mem_off;        /* ST_ABS: address. ST_FRAME: offset in the frame */
    /* function info */
    int param_count;
    CType param_types[8];
    uint8_t storage;    /* ST_xxx */
    uint8_t name_owned;
    uint8_t is_static;
    uint8_t is_const;   /* variable is const-qualified */
    uint8_t is_defined; /* function: body compiled. Global: has an initializer */
    uint8_t has_cval;   /* const scalar whose value is known at compile time */
    int64_t cval_i;     /* has_cval: integer value (integer types) */
    double  cval_f;     /* has_cval: value (float / double) */
} Symbol;

#define HAS_MACRO_VAL(s) ((s)->macro_val && (s)->macro_val[0])

/* ================================================================
 *  Function Context (code generation)
 * ================================================================ */

typedef struct {
    Buf code;
    int nparams;
    uint8_t param_wasm_types[8];
    CType param_ctypes[8];
    uint32_t param_sig;  /* hash of the full parameter types (prototype vs definition) */
    int nlocals;
    uint8_t local_types[CW_MAX_LOCALS];
    char *name;          /* function name for export */
    CType return_type;
    int call_fixups[CW_MAX_FIXUPS];
    int ncall_fixups;
    /* Memory-backed locals (arrays, structs, address-taken scalars) live in
     * a frame; fp_local holds its base. The assembler decides where the
     * frame is (see apply_frames in assemble.c). */
    int frame_size;
    int fp_local;        /* -1 until the function needs a frame */
    int *ret_sites;      /* code offset of every `return` opcode (heap) */
    int nret_sites, ret_cap;
    /* Temporary locals are pooled (cw_tmp_get / cw_tmp_put) so a function
     * needs as many as are live at once, not one per use.
     * 0 = not a temporary, 1 = free temporary, 2 = temporary in use. */
    uint8_t tmp_state[CW_MAX_LOCALS];
    int sw_pass_local;   /* second-pass flag shared by the switches (stmt.c), -1 = none */
} FuncCtx;

/* func_bufs[CW_SCRATCH_FUNC] is a spare context: constant expressions and
 * sizeof operands are compiled into it and thrown away. */
#define CW_SCRATCH_FUNC MAX_FUNCS

/* ================================================================
 *  Control Flow Stack
 * ================================================================ */

enum { CTRL_IF, CTRL_FOR, CTRL_WHILE, CTRL_DO, CTRL_SWITCH, CTRL_BLOCK };

typedef struct {
    int kind;
    int break_depth;
    int cont_depth;
    /* for-loop increment buffer */
    Buf *incr_buf;
} CtrlEntry;

/* ================================================================
 *  Tokens
 * ================================================================ */

enum {
    TOK_EOF = 0, TOK_NAME, TOK_INT_LIT, TOK_FLOAT_LIT, TOK_DOUBLE_LIT, TOK_STR_LIT, TOK_CHAR_LIT,
    /* punctuation */
    TOK_LPAREN, TOK_RPAREN, TOK_LBRACE, TOK_RBRACE, TOK_LBRACKET, TOK_RBRACKET,
    TOK_SEMI, TOK_COMMA, TOK_DOT, TOK_ARROW,
    /* operators */
    TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_PERCENT,
    TOK_AMP, TOK_PIPE, TOK_CARET, TOK_TILDE, TOK_BANG,
    TOK_LT, TOK_GT, TOK_LSHIFT, TOK_RSHIFT,
    TOK_EQ, TOK_NE, TOK_LE, TOK_GE,
    TOK_AND_AND, TOK_OR_OR,
    TOK_ASSIGN, TOK_PLUS_EQ, TOK_MINUS_EQ, TOK_STAR_EQ, TOK_SLASH_EQ,
    TOK_PERCENT_EQ, TOK_AMP_EQ, TOK_PIPE_EQ, TOK_CARET_EQ,
    TOK_LSHIFT_EQ, TOK_RSHIFT_EQ,
    TOK_INC, TOK_DEC,
    TOK_QUESTION, TOK_COLON,
    /* keywords */
    TOK_IF, TOK_ELSE, TOK_FOR, TOK_WHILE, TOK_DO, TOK_SWITCH,
    TOK_CASE, TOK_DEFAULT, TOK_BREAK, TOK_CONTINUE, TOK_RETURN,
    TOK_INT, TOK_FLOAT, TOK_DOUBLE, TOK_VOID, TOK_CHAR,
    TOK_STATIC, TOK_CONST, TOK_UNSIGNED, TOK_LONG,
    TOK_SHORT, TOK_SIGNED, TOK_BOOL, TOK_STRUCT,
    TOK_INT8, TOK_INT16, TOK_INT32, TOK_INT64, TOK_SIZE_T,
    TOK_UINT8, TOK_UINT16, TOK_UINT32, TOK_UINT64,
    TOK_SIZEOF,
    TOK_QUAL,         /* inline, register, volatile, restrict: accepted and ignored */
    TOK_EXTERN,       /* not supported; reported, then ignored */
    TOK_UNSUPPORTED,  /* typedef, enum, union, goto: the word is in tok_sval */
    TOK_PP_DONE,      /* in a #if only: a character that is not part of any token */
};

/* Headers whose constants are defined (cw_hdr_consts): conez_api.h defines
 * them all, the standard headers the ones C puts there. */
enum { CW_HDR_API = 1, CW_HDR_BOOL = 2, CW_HDR_NULL = 4, CW_HDR_MATH = 8 };
extern int cw_hdr_consts;

/* ================================================================
 *  Global Compiler State
 * ================================================================ */

/* The tables have one extra function slot: CW_SCRATCH_FUNC. */
#ifdef C2WASM_EMBEDDED
extern Symbol *syms;
extern FuncCtx *func_bufs;
extern CtrlEntry *ctrl_stk;
extern char *data_buf;
#else
extern Symbol syms[MAX_SYMS];
extern FuncCtx func_bufs[MAX_FUNCS + 1];
extern CtrlEntry ctrl_stk[MAX_CTRL];
extern char data_buf[MAX_STRINGS];
#endif
extern int nsym;
extern int cur_scope;
extern int nfuncs;
extern int cur_func;
extern int ctrl_sp;
extern int block_depth;
extern int data_len;

/* The text being lexed: the source file, an #include'd file or a macro's
 * replacement text (see the input stack in lexer.c). */
extern char *source;
extern int src_len;
extern int src_pos;
extern int line_num;
extern char *src_file;

extern int tok;
extern int tok_ival;
extern int64_t tok_i64;
extern int tok_int_is_64;
extern int tok_int_unsigned;
extern int cw_tok_int_has_u; /* integer literal written with a U suffix */
extern float tok_fval;
extern double tok_dval;      /* double-precision float literal value */
extern char *tok_sval;       /* string/name value (TOK_SVAL_MAX bytes) */
extern int tok_slen;         /* string literal length */

extern int had_error;

#define GLOBAL_HEAP_PTR 0
#define GLOBAL_LINE     1
#define CW_NUM_GLOBALS  2    /* then the program's scalar globals, then the
                                stack pointer when a module needs it */

extern int has_setup;
extern int has_loop;
extern int type_had_const;
extern int type_had_unsigned;
extern int type_last_struct_id;   /* struct ID after parse_type_spec, or -1 */
extern int cw_type_static;        /* parse_type_spec saw 'static' */

/* > 0 while compiling code that is thrown away (sizeof operand, constant
 * expression): nothing that outlives the expression may be changed. */
extern int cw_no_side_effects;

/* File-scope scalars held in wasm globals (ST_GLOBAL): their indices follow
 * the CW_NUM_GLOBALS fixed ones. */
extern int cw_nuser_globals;

/* cw_callgraph[f] has bit g set when function f calls function g. */
extern uint8_t cw_callgraph[MAX_FUNCS][(MAX_FUNCS + 7) / 8];

/* ================================================================
 *  Helpers
 * ================================================================ */

#define CODE (&func_bufs[cur_func].code)

#if defined(__GNUC__) || defined(__clang__)
#define CW_NOINLINE __attribute__((noinline))
#define CW_PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define CW_NOINLINE
#define CW_PRINTF(a, b)
#endif

/* main.c */
void error_at(const char *msg);
void cw_stack_fatal(void);
void error_fmt(const char *fmt, ...) CW_PRINTF(1, 2);
void warn_fmt(const char *fmt, ...) CW_PRINTF(1, 2);
Symbol *find_sym(const char *name);                 /* variable / function / import */
Symbol *find_sym_kind(const char *name, SymKind kind);
Symbol *add_sym(const char *name, SymKind kind, CType ct);
Symbol *add_sym_static(const char *name, SymKind kind, CType ct);  /* name not copied */
void cw_sym_release(Symbol *s);                     /* free what a symbol owns */
void *cw_hold(void *p);     /* p is freed by c2wasm_reset() if the compile ends early... */
void cw_unhold(void *p);    /* ...until it is released again */
void cw_pop_scope(int target_scope);
int add_string(const char *s, int len);
int add_data_zeros(int size, int align);
int alloc_local(uint8_t wtype);
int cw_tmp_get(uint8_t wtype);          /* borrow a temporary local */
void cw_tmp_put(int idx);               /* give it back */
int cw_frame_alloc(int size, int align);
int cw_fp_local(void);
void cw_add_ret_site(void);

static inline int cw_is_ident_start(int c) { return isalpha(c) || c == '_'; }
static inline int cw_is_ident_char(int c)  { return isalnum(c) || c == '_'; }

static inline int ctype_is_unsigned(CType ct) {
    return ct == CT_UCHAR || ct == CT_USHORT || ct == CT_UINT || ct == CT_ULONG_LONG;
}
/* char and short types: held as an i32 that is always in the type's range */
static inline int ctype_is_small(CType ct) {
    return ct == CT_CHAR || ct == CT_UCHAR || ct == CT_SHORT || ct == CT_USHORT;
}
static inline int ctype_is_i64(CType ct) {
    return ct == CT_LONG_LONG || ct == CT_ULONG_LONG;
}
static inline int ctype_is_float(CType ct) {
    return ct == CT_FLOAT || ct == CT_DOUBLE;
}
static inline int ctype_sizeof(CType ct) {
    if (ct == CT_CHAR || ct == CT_UCHAR || ct == CT_VOID) return 1;
    if (ct == CT_SHORT || ct == CT_USHORT) return 2;
    if (ct == CT_LONG_LONG || ct == CT_ULONG_LONG || ct == CT_DOUBLE) return 8;
    return 4;
}

static inline uint8_t ctype_to_wasm(CType ct) {
    switch (ct) {
    case CT_LONG_LONG:
    case CT_ULONG_LONG: return WASM_I64;
    case CT_FLOAT:      return WASM_F32;
    case CT_DOUBLE:     return WASM_F64;
    default:            return WASM_I32;
    }
}

/* ================================================================
 *  Constant folding slots
 *
 *  Three-slot ring (oldest → newest): fold_p, fold_a, fold_b.
 *  Each const-emit shifts: fold_p ← fold_a ← fold_b ← new.
 *  A binary op folds the adjacent pair fold_a + fold_b; on success the
 *  predecessor fold_p slides into fold_a so an enclosing op can fold against
 *  it. Non-const emits break adjacency naturally because the next const
 *  won't satisfy `fold_b.buf_end == CODE->len`.
 *
 *  A slot is (buffer, start, end) and the buffer is always the current
 *  function's code Buf, so the slots must be cleared (fold_reset) whenever
 *  that Buf's contents are swapped for another buffer or its length is
 *  rewound: otherwise offsets recorded in one buffer are matched against
 *  another and real code is "folded" away.
 * ================================================================ */

typedef struct {
    int   valid;       /* 0=none, 1=i32, 2=i64, 3=f32, 4=f64 */
    Buf  *buf;         /* buffer the offsets refer to (function-scoped) */
    int   buf_start;
    int   buf_end;
    int32_t ival32;
    int64_t ival64;
    float   fval32;
    double  fval64;
} FoldSlot;
extern FoldSlot fold_p, fold_a, fold_b;

static inline void fold_reset(void) {
    fold_p.valid = fold_a.valid = fold_b.valid = 0;
}

/* ================================================================
 *  Emit Helpers
 * ================================================================ */

static inline void emit_op(int op) { buf_byte(CODE, op); }

static inline void emit_i32_const(int32_t v) {
    fold_p = fold_a; fold_a = fold_b;
    fold_b.valid = 1;
    fold_b.buf = CODE;
    fold_b.buf_start = CODE->len;
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, v);
    fold_b.buf_end = CODE->len;
    fold_b.ival32 = v;
}
static inline void emit_f32_const(float v) {
    fold_p = fold_a; fold_a = fold_b;
    fold_b.valid = 3;
    fold_b.buf = CODE;
    fold_b.buf_start = CODE->len;
    buf_byte(CODE, OP_F32_CONST); buf_f32(CODE, v);
    fold_b.buf_end = CODE->len;
    fold_b.fval32 = v;
}
static inline void emit_f64_const(double v) {
    fold_p = fold_a; fold_a = fold_b;
    fold_b.valid = 4;
    fold_b.buf = CODE;
    fold_b.buf_start = CODE->len;
    buf_byte(CODE, OP_F64_CONST); buf_f64(CODE, v);
    fold_b.buf_end = CODE->len;
    fold_b.fval64 = v;
}
static inline void emit_i64_const(int64_t v) {
    fold_p = fold_a; fold_a = fold_b;
    fold_b.valid = 2;
    fold_b.buf = CODE;
    fold_b.buf_start = CODE->len;
    buf_byte(CODE, OP_I64_CONST); buf_sleb64(CODE, v);
    fold_b.buf_end = CODE->len;
    fold_b.ival64 = v;
}
/* An i32 constant that takes no part in constant folding. */
static inline void emit_i32_raw(int32_t v) {
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, v);
}
static inline void emit_call(int func_idx) {
    buf_byte(CODE, OP_CALL);
    FuncCtx *f = &func_bufs[cur_func];
    if (f->ncall_fixups >= CW_MAX_FIXUPS)
        cw_fatal("%s:%d: error: too many function calls in one function (limit %d)\n",
                 src_file ? src_file : "<input>", line_num, CW_MAX_FIXUPS);
    f->call_fixups[f->ncall_fixups++] = f->code.len;
    buf_uleb(CODE, func_idx);
    if (func_idx < IMP_COUNT) { if (!cw_no_side_effects) imp_used[func_idx] = 1; }
    else if (cur_func < MAX_FUNCS && func_idx - IMP_COUNT < MAX_FUNCS) {
        int g = func_idx - IMP_COUNT;
        cw_callgraph[cur_func][g >> 3] |= (uint8_t)(1 << (g & 7));
    }
}
static inline void emit_global_get(int idx) {
    buf_byte(CODE, OP_GLOBAL_GET); buf_uleb(CODE, idx);
}
static inline void emit_global_set(int idx) {
    buf_byte(CODE, OP_GLOBAL_SET); buf_uleb(CODE, idx);
}
static inline void emit_local_get(int idx) {
    buf_byte(CODE, OP_LOCAL_GET); buf_uleb(CODE, idx);
}
static inline void emit_local_set(int idx) {
    buf_byte(CODE, OP_LOCAL_SET); buf_uleb(CODE, idx);
}
static inline void emit_local_tee(int idx) {
    buf_byte(CODE, OP_LOCAL_TEE); buf_uleb(CODE, idx);
}
static inline void emit_i32_store(int offset) {
    buf_byte(CODE, OP_I32_STORE); buf_uleb(CODE, 2); buf_uleb(CODE, offset);
}
/* Load / store a value of C type `ct` at [address on the stack] + offset.
 * Pointers, and anything else that is not a char / short / 64-bit / float
 * type, are 4-byte i32. */
static inline void emit_load(CType ct, int offset) {
    int op, al;
    if (ct == CT_LONG_LONG || ct == CT_ULONG_LONG) { op = OP_I64_LOAD; al = 3; }
    else if (ct == CT_DOUBLE) { op = OP_F64_LOAD; al = 3; }
    else if (ct == CT_FLOAT)  { op = OP_F32_LOAD; al = 2; }
    else if (ct == CT_CHAR)   { op = OP_I32_LOAD8_S; al = 0; }
    else if (ct == CT_UCHAR)  { op = OP_I32_LOAD8_U; al = 0; }
    else if (ct == CT_SHORT)  { op = OP_I32_LOAD16_S; al = 1; }
    else if (ct == CT_USHORT) { op = OP_I32_LOAD16_U; al = 1; }
    else { op = OP_I32_LOAD; al = 2; }
    buf_byte(CODE, op); buf_uleb(CODE, al); buf_uleb(CODE, offset);
}
static inline void emit_store(CType ct, int offset) {
    int op, al;
    if (ct == CT_LONG_LONG || ct == CT_ULONG_LONG) { op = OP_I64_STORE; al = 3; }
    else if (ct == CT_DOUBLE) { op = OP_F64_STORE; al = 3; }
    else if (ct == CT_FLOAT)  { op = OP_F32_STORE; al = 2; }
    else if (ct == CT_CHAR || ct == CT_UCHAR) { op = OP_I32_STORE8; al = 0; }
    else if (ct == CT_SHORT || ct == CT_USHORT) { op = OP_I32_STORE16; al = 1; }
    else { op = OP_I32_STORE; al = 2; }
    buf_byte(CODE, op); buf_uleb(CODE, al); buf_uleb(CODE, offset);
}
/* memory.fill: [dest, byte, count] -> []   memory.copy: [dest, src, count] -> [] */
static inline void emit_memory_fill(void) {
    buf_byte(CODE, 0xFC); buf_uleb(CODE, 0x0B); buf_byte(CODE, 0x00);
}
static inline void emit_memory_copy(void) {
    buf_byte(CODE, 0xFC); buf_uleb(CODE, 0x0A); buf_byte(CODE, 0x00); buf_byte(CODE, 0x00);
}
static inline void emit_block(void)  { buf_byte(CODE, OP_BLOCK); buf_byte(CODE, WASM_VOID); block_depth++; }
static inline void emit_loop(void)   { buf_byte(CODE, OP_LOOP);  buf_byte(CODE, WASM_VOID); block_depth++; }
static inline void emit_if_void(void){ buf_byte(CODE, OP_IF);    buf_byte(CODE, WASM_VOID); block_depth++; }
static inline void emit_if_i32(void) { buf_byte(CODE, OP_IF);    buf_byte(CODE, WASM_I32);  block_depth++; }
static inline void emit_if_f32(void) { buf_byte(CODE, OP_IF);    buf_byte(CODE, WASM_F32);  block_depth++; }
static inline void emit_if_f64(void) { buf_byte(CODE, OP_IF);    buf_byte(CODE, WASM_F64);  block_depth++; }
static inline void emit_if_i64(void) { buf_byte(CODE, OP_IF);    buf_byte(CODE, WASM_I64);  block_depth++; }
static inline void emit_else(void)   { buf_byte(CODE, OP_ELSE); }
static inline void emit_end(void)    { buf_byte(CODE, OP_END); block_depth--; }
static inline void emit_br(int d)    { buf_byte(CODE, OP_BR); buf_uleb(CODE, d); }
static inline void emit_br_if(int d) { buf_byte(CODE, OP_BR_IF); buf_uleb(CODE, d); }
static inline void emit_drop(void)   { buf_byte(CODE, OP_DROP); }
/* Every `return` goes through here: the assembler restores the stack
 * pointer in front of each one in a function with a stack frame. */
static inline void emit_return(void) { cw_add_ret_site(); buf_byte(CODE, OP_RETURN); }

/* Narrow the i32 on top of stack to 8 bits. unsigned char: zero-extend
 * (x & 0xFF). signed char: sign-extend the low byte ((x<<24)>>24) — the
 * shift idiom is used instead of i32.extend8_s so it works on wasm3
 * builds without the sign-extension proposal. */
static inline void emit_narrow_u8(void) {
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, 0xFF);
    emit_op(OP_I32_AND);
}
static inline void emit_narrow_s8(void) {
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, 24);
    emit_op(OP_I32_SHL);
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, 24);
    emit_op(OP_I32_SHR_S);
}

/* The same for 16 bits (short). */
static inline void emit_narrow_u16(void) {
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, 0xFFFF);
    emit_op(OP_I32_AND);
}
static inline void emit_narrow_s16(void) {
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, 16);
    emit_op(OP_I32_SHL);
    buf_byte(CODE, OP_I32_CONST); buf_sleb(CODE, 16);
    emit_op(OP_I32_SHR_S);
}

/* Coerce top of wasm stack to i32 (signed target) */
static inline void emit_coerce_i32(CType from) {
    if (from == CT_FLOAT) emit_op(OP_I32_TRUNC_F32_S);
    else if (from == CT_DOUBLE) emit_op(OP_I32_TRUNC_F64_S);
    else if (from == CT_LONG_LONG || from == CT_ULONG_LONG) emit_op(OP_I32_WRAP_I64);
    /* CT_UCHAR/CT_UINT → already i32, no-op */
}
/* Coerce top of wasm stack to i64 (sign/zero-extend based on source) */
static inline void emit_coerce_i64(CType from) {
    if (from == CT_INT || from == CT_CHAR || from == CT_SHORT || from == CT_CONST_STR)
        emit_op(OP_I64_EXTEND_I32_S);
    else if (from == CT_UCHAR || from == CT_USHORT || from == CT_UINT)
        emit_op(OP_I64_EXTEND_I32_U);
    else if (from == CT_FLOAT) emit_op(OP_I64_TRUNC_F32_S);
    else if (from == CT_DOUBLE) emit_op(OP_I64_TRUNC_F64_S);
    /* CT_ULONG_LONG → already i64, no-op */
}
/* Coerce top of wasm stack to f32 */
static inline void emit_coerce_f32(CType from) {
    if (from == CT_INT || from == CT_CHAR || from == CT_SHORT || from == CT_CONST_STR)
        emit_op(OP_F32_CONVERT_I32_S);
    else if (from == CT_UCHAR || from == CT_USHORT || from == CT_UINT)
        emit_op(OP_F32_CONVERT_I32_U);
    else if (from == CT_LONG_LONG)
        emit_op(OP_F32_CONVERT_I64_S);
    else if (from == CT_ULONG_LONG)
        emit_op(OP_F32_CONVERT_I64_U);
    else if (from == CT_DOUBLE)
        emit_op(OP_F32_DEMOTE_F64);
    /* CT_FLOAT -> no-op, already f32 */
}
/* Coerce top of wasm stack to f64 */
static inline void emit_promote_f64(CType from) {
    if (from == CT_FLOAT) emit_op(OP_F64_PROMOTE_F32);
    else if (from == CT_INT || from == CT_CHAR || from == CT_SHORT || from == CT_CONST_STR)
        emit_op(OP_F64_CONVERT_I32_S);
    else if (from == CT_UCHAR || from == CT_USHORT || from == CT_UINT) emit_op(OP_F64_CONVERT_I32_U);
    else if (from == CT_LONG_LONG) emit_op(OP_F64_CONVERT_I64_S);
    else if (from == CT_ULONG_LONG) emit_op(OP_F64_CONVERT_I64_U);
}
/* Emit the conversion between two scalar types. This is the raw emitter:
 * the parser calls cw_coerce() (expr.c), which also folds constants and
 * rejects void and struct operands. */
static inline void emit_coerce(CType from, CType to) {
    if (from == to) return;
    if (to == CT_UCHAR) {
        /* Convert to i32, then narrow to 8 bits (mod 256). Previously
         * uchar was lumped with uint and left 32-bit — so e.g.
         * `unsigned char c = 255 + 128;` stored 383 instead of 127. */
        if (from == CT_FLOAT) emit_op(OP_I32_TRUNC_F32_U);
        else if (from == CT_DOUBLE) emit_op(OP_I32_TRUNC_F64_U);
        else if (from == CT_LONG_LONG || from == CT_ULONG_LONG) emit_op(OP_I32_WRAP_I64);
        emit_narrow_u8();
    } else if (to == CT_CHAR) {
        if (from == CT_FLOAT) emit_op(OP_I32_TRUNC_F32_S);
        else if (from == CT_DOUBLE) emit_op(OP_I32_TRUNC_F64_S);
        else if (from == CT_LONG_LONG || from == CT_ULONG_LONG) emit_op(OP_I32_WRAP_I64);
        emit_narrow_s8();
    } else if (to == CT_USHORT) {
        if (from == CT_FLOAT) emit_op(OP_I32_TRUNC_F32_U);
        else if (from == CT_DOUBLE) emit_op(OP_I32_TRUNC_F64_U);
        else if (from == CT_LONG_LONG || from == CT_ULONG_LONG) emit_op(OP_I32_WRAP_I64);
        if (from != CT_UCHAR) emit_narrow_u16();
    } else if (to == CT_SHORT) {
        if (from == CT_FLOAT) emit_op(OP_I32_TRUNC_F32_S);
        else if (from == CT_DOUBLE) emit_op(OP_I32_TRUNC_F64_S);
        else if (from == CT_LONG_LONG || from == CT_ULONG_LONG) emit_op(OP_I32_WRAP_I64);
        if (from != CT_CHAR && from != CT_UCHAR) emit_narrow_s16();
    } else if (to == CT_UINT) {
        /* float→uint: unsigned trunc */
        if (from == CT_FLOAT) emit_op(OP_I32_TRUNC_F32_U);
        else if (from == CT_DOUBLE) emit_op(OP_I32_TRUNC_F64_U);
        else if (from == CT_LONG_LONG || from == CT_ULONG_LONG) emit_op(OP_I32_WRAP_I64);
        /* CT_INT/CT_CHAR/CT_UCHAR/CT_CONST_STR → already i32 */
    } else if (to == CT_ULONG_LONG) {
        if (from == CT_UCHAR || from == CT_USHORT || from == CT_UINT) emit_op(OP_I64_EXTEND_I32_U);
        else if (from == CT_INT || from == CT_CHAR || from == CT_SHORT || from == CT_CONST_STR)
            emit_op(OP_I64_EXTEND_I32_S);
        else if (from == CT_FLOAT) emit_op(OP_I64_TRUNC_F32_U);
        else if (from == CT_DOUBLE) emit_op(OP_I64_TRUNC_F64_U);
        /* CT_LONG_LONG → already i64, same bit pattern */
    } else if (to == CT_INT || to == CT_CONST_STR) {
        emit_coerce_i32(from);
    } else if (to == CT_LONG_LONG) {
        emit_coerce_i64(from);
    } else if (to == CT_FLOAT) {
        emit_coerce_f32(from);
    } else if (to == CT_DOUBLE) {
        emit_promote_f64(from);
    }
}

/* Type operations (type_ops.c) */
TypeInfo type_base(CType ct);
TypeInfo type_base_struct(int struct_id);
TypeInfo type_pointer(TypeInfo base);
TypeInfo type_array(TypeInfo base, int size);
TypeInfo type_decay(TypeInfo t);
int type_is_pointer(TypeInfo t);
int type_is_array(TypeInfo t);
int type_is_scalar(TypeInfo t);
int type_is_struct(TypeInfo t);
int type_is_struct_ptr(TypeInfo t);
CType type_base_ctype(TypeInfo t);
CType type_value_ctype(TypeInfo t);   /* the type's value on the wasm stack */
int type_element_size(TypeInfo t);
int type_sizeof(TypeInfo t);
int type_alignof(TypeInfo t);
TypeInfo type_deref(TypeInfo t);
int type_compatible(TypeInfo a, TypeInfo b);
uint32_t cw_type_hash(uint32_t h, TypeInfo t);

/* ================================================================
 *  Cross-file function declarations
 * ================================================================ */

/* lexer.c */
void lex_init(void);
void lex_reset(void);                 /* drop every pending input; free owned text */
int next_token(void);
const char *cw_prev_sval(void);       /* text of the token before the current one */
void expect(int t);
int accept(int t);
const char *tok_name(int t);
void synchronize(int stop_at_semi, int stop_at_brace, int stop_at_rparen);
int cw_input_push_include(char *data, int len, char *path);  /* takes ownership of both */
int cw_input_include_depth(void);
void cw_scan_addr_taken(const char *text, int len);
int cw_addr_taken(const char *name);
int cw_lex_ch(void);                  /* the directive parser reads characters... */
int cw_lex_advance(void);
int cw_lex_peek(void);
void cw_lex_pp_begin(void);           /* ...and a #if line's tokens */
int cw_lex_pp_token(void);
void cw_lex_pp_end(void);
int cw_lex_is_predefined(const char *name);   /* __LINE__, __FILE__, ... */
int cw_macro_defined(const char *name);       /* what #ifdef asks */
int cw_lex_peek_colon(void);

/* preproc.c */
void preproc_init(void);
void preproc_reset(void);
/* Prefix for the files #include "..." opens (NULL: none). Set by an
 * embedder before a compile; see pp_include_file(). */
extern const char *cw_include_root;
int preproc_line(void);  /* handle the directive at the '#' the lexer is at */
int preproc_skipping(void);  /* returns 1 if inside #if 0 / #ifdef skip block */
int cw_pp_file_begin(void);           /* an #include'd file starts / ends: its */
void cw_pp_file_end(int saved_base);  /* #if ... #endif must balance within it */
Symbol *cw_api_lookup(const char *name);  /* a conez_api.h function, on first use */
void set_macro_val(Symbol *s, const char *value);

/* type.c */
CType parse_type_spec(void);       /* base type and qualifiers; does not take '*' */
int parse_ptr_stars(int *last_const);  /* '*' and qualifiers; returns the count */
TypeInfo parse_type_name(void);    /* type-spec plus '*'s: casts and sizeof(type) */
TypeInfo type_from_spec(CType base);   /* TypeInfo for what parse_type_spec returned */
int is_type_keyword(int t);
void type_init(void);

/* A compile-time constant: the result of cw_parse_const(). */
typedef struct {
    CType ct;        /* CT_INT, CT_UINT, CT_LONG_LONG, CT_ULONG_LONG, CT_FLOAT, CT_DOUBLE */
    int64_t i;       /* integer types (CT_INT / CT_UINT: the 32-bit value, sign- or zero-extended) */
    double f;        /* CT_FLOAT / CT_DOUBLE */
} ConstVal;

/* expr.c */
void expr_init(void);
CType expr(void);
CType assignment_expr(void);
void cw_coerce(CType from, CType to);     /* convert the value on the stack */
void cw_emit_truthy(CType t);             /* value -> i32 that is non-zero iff it is */
void cw_discard(CType t);                 /* drop an expression's value */
TypeInfo cw_expr_type(void);              /* full type of the last expression */
int cw_last_expr_is_const_zero(void);
/* Parse an assignment-expression that must be a constant; the value is
 * converted to `want` (CT_VOID: keep the expression's own type). */
int cw_parse_const(ConstVal *out, CType want);
int cw_parse_const_int(const char *what, int64_t *out);
int cw_builtin_called(const char *name);   /* a builtin (printf, sqrtf, ...) already called? */
void cw_emit_sym_addr(Symbol *s);         /* push the address of a memory-backed variable */
void cw_code_swapped(void);               /* call when a function's code Buf is swapped or rewound */
void cw_code_delete(int pos, int n, int fx_mark);   /* remove n bytes of code at pos */
int cw_tail_const(int start, CType t, ConstVal *out);  /* is the code since `start` one constant? */
void cw_emit_zero(CType t);               /* push the zero of a type */

/* stmt.c */
TypeInfo cw_parse_array_dims(TypeInfo elem, int *incomplete);  /* the [N][M]... of a declarator */
void parse_top_level(void);
void parse_block(void);
void parse_stmt(void);
void stmt_init(void);

/* assemble.c */
Buf assemble_to_buf(void);
void assemble_reset(void);
void assemble(const char *outpath);

/* main.c */
void cw_compile(void);
Buf c2wasm_compile_buffer(const char *src, int len, const char *filename);
void c2wasm_reset(void);

#endif /* C2WASM_H */
