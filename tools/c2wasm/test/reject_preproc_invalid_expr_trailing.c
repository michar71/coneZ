/* reject: trailing garbage in #if expression */

#if 1..2
int x = 1;
#endif

void setup(void) {
}

void loop(void) {
}
// ERROR: 3: invalid float literal
