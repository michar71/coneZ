/* Test: long long (i64) type support */
// EXPECTED:
// 1696000000123
// 1700000001123
// 3392000000246
// 1696000000123
// 0
// 102
// -807049093
// -807049093
// 1700000000123
// 1700000000123
#include <conez_api.h>

long long global_time = 0;

void setup(void) {
    /* i64 results of API calls (their values depend on the host: not printed) */
    long long t0 = get_epoch_ms();
    long long t1 = get_uptime_ms();
    (void)t0; (void)t1;

    /* i64 arithmetic */
    long long now = 1700000000123LL;
    long long uptime = 4000000000LL;
    long long diff = now - uptime;
    long long sum = now + 1000;
    long long product = diff * 2;
    print_i64(diff);
    print_i64(sum);
    print_i64(product);

    /* i64 comparison */
    if (now > uptime) {
        print_i64(diff);
    }
    print_i32(uptime > now);

    /* i64 increment/decrement */
    long long counter = 0;
    counter++;
    ++counter;
    counter--;

    /* i64 compound assignment */
    counter += 100;
    counter -= 50;
    counter *= 2;
    print_i64(counter);

    /* i64 to/from int conversion */
    int ms_low = (int)now;
    long long from_int = (long long)ms_low;
    print_i32(ms_low);
    print_i64(from_int);

    /* i64 to/from double */
    double d = (double)now;
    long long from_double = (long long)d;
    print_i64(from_double);

    /* Store to global */
    global_time = now;
    print_i64(global_time);
}
