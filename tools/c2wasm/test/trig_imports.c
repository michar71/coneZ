/* Test inverse trig and origin imports */
// HOSTS: node fwhost (the simulator has a mock GPS origin, not 0)
// EXPECTED:
// 0.523599
// 1.0472
// 0.785398
// 0
// 0
#include <conez_api.h>

void setup(void) {
    float a = asinf(0.5f);
    float b = acosf(0.5f);
    float c = atanf(1.0f);
    print_f32(a);
    print_f32(b);
    print_f32(c);

    float lat = get_origin_lat();
    float lon = get_origin_lon();
    print_f32(lat);
    print_f32(lon);
}
