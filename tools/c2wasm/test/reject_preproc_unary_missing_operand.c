/* reject: missing operand after unary operator in #if */

#if !
int x = 1;
#endif

void setup(void) {
}

void loop(void) {
}
// ERROR: 3: #if expression is incomplete (a value is missing)
