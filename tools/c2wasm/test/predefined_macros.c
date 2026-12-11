/* Test: common predefined preprocessor macros
 *
 * __DATE__ and __TIME__ change with every build, so only their form is
 * checked. The line numbers printed depend on this file's layout: after
 * editing it, run `node run_runtime.js --update predefined_macros` twice
 * (the first run changes the length of the EXPECTED block itself).
 * make verify skips this test: its module changes with every build.
 */
// EXPECTED:
// 1
// 199901
// 0
// 1
// 73
// 11
// 1
// 8
// 1
// 1
#include <conez_api.h>

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

int g_line = __LINE__;
int g_stdc = __STDC__;
int g_stdc_ver = __STDC_VERSION__;
int g_hosted = __STDC_HOSTED__;
int g_ctr0 = __COUNTER__;
int g_ctr1 = __COUNTER__;

#if __STDC__
int g_if_stdc = 1;
#else
int g_if_stdc = 0;
#endif

#if __LINE__ > 0
int g_if_line = 1;
#else
int g_if_line = 0;
#endif

void setup(void) {
    const char *g_file = __FILE__;
    const char *g_date = __DATE__;
    const char *g_time = __TIME__;
    int local_line = __LINE__;
    print_i32(g_stdc);
    print_i32(g_stdc_ver);
    print_i32(g_hosted);
    print_i32(g_ctr1 - g_ctr0);
    print_i32(g_if_stdc + g_if_line + local_line + g_line);
    print_i32(len(g_date));                             /* "Mmm dd yyyy" */
    print_i32(g_date[3] == ' ' && g_date[6] == ' ');
    print_i32(len(g_time));                             /* "hh:mm:ss" */
    print_i32(g_time[2] == ':' && g_time[5] == ':');
    int fl = len(g_file);                               /* ends in this file's name */
    print_i32(fl >= 19 && g_file[fl - 19] == 'p' && g_file[fl - 2] == '.' && g_file[fl - 1] == 'c');
}

void loop(void) {
}
