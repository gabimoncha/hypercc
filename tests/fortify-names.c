// No libc headers. These names belong to the application, including an
// external symbol with the same prototype as the bundled function.
#ifdef __cplusplus
extern "C" {
#endif
extern long send(int, const void *, unsigned long, int);
extern int poll(int);
unsigned long strlcpy(char *d, const char *s, unsigned long n) {
    (void)d;
    (void)s;
    return n + 9;
}
int probe(int i) {
    char d[8];
    return (int)strlcpy(d, "abc", sizeof d) + (int)send(i, "x", 1, 0) + poll(i);
}
#ifdef __cplusplus
}
#endif
