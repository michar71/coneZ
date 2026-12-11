/* Review R112: an #error that continues on the next line is reported at
 * the line it starts on. */
#error this message \
       continues here
void setup(void) {}
// ERROR: 3: #error this message continues here
