#import <Foundation/Foundation.h>
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
typedef struct { long a, b, c; } L3; typedef struct { long a, b; } L2; typedef struct { double x, y, z; } D3;
extern long f8(long, long, long, long, long, long, long, long); extern long f10(long, long, long, long, long, long, long, long, long, void *);
extern L3 g8(long, long, long, long, long, long, long, long); extern L2 h8(long, long, long, long, long, long, long, long); extern L2 h7(long, long, long, long, long, long, long); extern D3 k8(long, long, long, long, long, long, long, long, double);
typedef struct { float x, y, z; } F3;
extern double narrow(long, long, long, long, long, long, long, long, char, short, int, BOOL, long, unsigned char, int);
extern double floats(double, double, double, double, double, double, double, double, float, float, double, float, int);
extern double mixed(int, int, int, int, int, int, int, double, double, double, double, double, double, double, F3, int, signed char, float, unsigned short);
extern int check_callbacks(void *, void *, void *);
static double my_narrow(long a, long b, long c, long d, long e, long f, long g, long h, char i, short j, int k, BOOL l, long m, unsigned char n, int o) { return a + b + c + d + e + f + g + h + i * 2 + j * 3 + k * 5 + l * 7 + m * 11 + n * 13 + o * 17; }
static double my_floats(double a, double b, double c, double d, double e, double f, double g, double h, float i, float j, double k, float l, int m) { return a + b + c + d + e + f + g + h + i * 2 + j * 3 + k * 5 + l * 7 + m * 11; }
static double my_mixed(int a, int b, int c, int d, int e, int f, int g, double h, double i, double j, double k, double l, double m, double n, F3 o, int p, signed char q, float r, unsigned short s) { return a + b + c + d + e + f + g + h + i + j + k + l + m + n + o.x * 2 + o.y * 3 + o.z * 5 + p * 7 + q * 11 + r * 13 + s * 17; }
extern int va(char *, const char *, ...);
int run(void) {
  int failures = 0;
  long (*volatile p8)(long, long, long, long, long, long, long, long) = f8; long (*volatile p10)(long, long, long, long, long, long, long, long, long, void *) = f10;
  L3 (*volatile q8)(long, long, long, long, long, long, long, long) = g8; L2 (*volatile r8)(long, long, long, long, long, long, long, long) = h8; L2 (*volatile r7)(long, long, long, long, long, long, long) = h7; D3 (*volatile s8)(long, long, long, long, long, long, long, long, double) = k8;
  int (*volatile v)(char *, const char *, ...) = va;
  CHECK(p8(1, 2, 3, 4, 5, 6, 7, 8) == 12345678); CHECK(p10(1, 2, 3, 4, 5, 6, 7, 8, 9, (void *)10) == 1234567900);
  L3 t = q8(1, 2, 3, 4, 5, 6, 7, 8); CHECK(t.a == 1 && t.b == 45 && t.c == 8);
  L2 u = r8(1, 2, 3, 4, 5, 6, 7, 8); CHECK(u.a == 12345678 && u.b == 8); u = r7(1, 2, 3, 4, 5, 6, 7); CHECK(u.a == 1234567 && u.b == 7);
  D3 d = s8(1, 2, 3, 4, 5, 6, 7, 8, 1.5); CHECK(d.x == 1.5 && d.y == 8 && d.z == 1);
  CHECK(narrow(1, 2, 3, 4, 5, 6, 7, 8, -9, -1000, 70000, YES, 1L << 33, 250, -5) == my_narrow(1, 2, 3, 4, 5, 6, 7, 8, -9, -1000, 70000, YES, 1L << 33, 250, -5));
  CHECK(floats(1, 2, 3, 4, 5, 6, 7, 8, 1.5f, 2.5f, 3.5, 4.5f, -3) == my_floats(1, 2, 3, 4, 5, 6, 7, 8, 1.5f, 2.5f, 3.5, 4.5f, -3));
  F3 f3 = {1.5f, 2.5f, 3.5f}; CHECK(mixed(1, 2, 3, 4, 5, 6, 7, 1, 2, 3, 4, 5, 6, 7, f3, 9, -8, 2.5f, 60000) == my_mixed(1, 2, 3, 4, 5, 6, 7, 1, 2, 3, 4, 5, 6, 7, f3, 9, -8, 2.5f, 60000));
  CHECK(check_callbacks((void *)my_narrow, (void *)my_floats, (void *)my_mixed) == 0);
  char b[64]; CHECK(v(b, "%d %s %.1f %ld", 5, "x", 2.5, 1L << 33) == 18 && !strcmp(b, "5 x 2.5 8589934592"));
  return failures;
}
