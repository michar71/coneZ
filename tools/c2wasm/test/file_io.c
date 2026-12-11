/* Test file I/O import compilation with struct-based result types.
 *
 * c2wasm now supports structs, so file_stat_t and dir_entry_t can be
 * declared inline and passed by address to the host imports. We still
 * use literal mode/whence values since c2wasm intercepts conez_api.h
 * for imports and doesn't see its #define constants. */
// EXPECTED:
// 0
// 9
// 0
// 1
// 9
// 0
// 0
// 9
// /test.txt
// 9
// 1
// 2
// 0
// 0
// -1
#include <conez_api.h>

struct file_stat_t {
    int size;
    int type;
    int mtime;
};

struct dir_entry_t {
    int  type;
    char name[256];
};

void setup(void) {
    /* Open for write (mode 1), write, close */
    int h = file_open("/test.txt", 1);
    if (h >= 0) {
        file_write(h, "/test.txt", 9);
        file_close(h);
    }

    /* Stat the file */
    struct file_stat_t st;
    int rc = file_stat("/test.txt", (void *)&st);
    print_i32(rc);
    print_i32(st.size);
    print_i32(st.type);
    print_i32(st.mtime > 0);    /* the time of day: only that it is set */

    /* Read back */
    h = file_open("/test.txt", 0);  /* mode 0 = read */
    if (h >= 0) {
        int sz = file_size(h);
        int pos = file_tell(h);
        file_seek(h, 0, 0);   /* SET */
        int eof = file_eof(h);
        print_i32(sz);
        print_i32(pos);
        print_i32(eof);
        char buf[16];
        int n = file_read(h, buf, 16);
        print_i32(n);
        print_str(buf, n);
        print_str("\n", 1);
        print_i32(file_tell(h));
        print_i32(file_eof(h));
        file_close(h);
    }

    /* Directory listing. The test directory holds the module (/prog.wasm)
     * and /test.txt; the order the entries come in is the file system's. */
    struct dir_entry_t ent;
    int d = dir_open("/");
    if (d >= 0) {
        int count = 0, found = -1;
        while (dir_read(d, (void *)&ent) == 1) {
            count++;
            if (ent.name[0] == 't' && ent.name[1] == 'e' && ent.name[2] == 's' &&
                ent.name[3] == 't' && ent.name[4] == '.')
                found = ent.type;
        }
        dir_close(d);
        print_i32(count);
        print_i32(found);
    }

    /* Cleanup */
    print_i32(file_delete("/test.txt"));
    print_i32(file_stat("/test.txt", (void *)&st));
}
