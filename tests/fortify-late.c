#include <string.h>
#undef strlcpy
int probe(const char *s) {
    char b[4];
    return (int)strlcpy(b, s, sizeof b);
}
size_t strlcpy(char *d, const char *s, size_t n) {
    (void)d;
    (void)s;
    (void)n;
    return 42;
}
