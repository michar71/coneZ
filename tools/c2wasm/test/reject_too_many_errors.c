/* Review R110: a compile stops after 20 errors (a binary file, or one stray
 * character repeated, used to give one message per byte). */
void setup(void) {
    @ @ @ @ @
    @ @ @ @ @
    @ @ @ @ @
    @ @ @ @ @
    @ @ @ @ @
    @ @ @ @ @
}
// ERROR: 4: unexpected character '@'
// ERROR: 7: too many errors (20), stopping
