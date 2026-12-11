/* Review R71: #pragma once -- the header is read once however it is reached. */
// EXPECTED:
// 7
#include <conez_api.h>
#include "rv_once.h"
#include "rv_once.h"
#include "./rv_once.h"
void setup(void) { print_i32(once_fn()); }
