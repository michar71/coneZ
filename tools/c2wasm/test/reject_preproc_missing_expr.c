/* reject: missing #if expression */

#if
int x = 1;
#endif

void setup(void) {
}

void loop(void) {
}
// ERROR: 3: #if needs an expression
