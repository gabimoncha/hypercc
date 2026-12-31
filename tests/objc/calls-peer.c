#include <stdio.h>
#include <stdarg.h>
typedef struct { long a, b, c; } L3; typedef struct { long a, b; } L2; typedef struct { double x, y, z; } D3;
#define N8 ((((((a*10+b)*10+c)*10+d)*10+e)*10+f)*10+g)
long f8(long a,long b,long c,long d,long e,long f,long g,long h){return N8*10+h;}
long f10(long a,long b,long c,long d,long e,long f,long g,long h,long i,void*j){return (N8*10+h)*100+i*10+(long)j;}
L3 g8(long a,long b,long c,long d,long e,long f,long g,long h){return (L3){a,d*10+e,h};}
L2 h8(long a,long b,long c,long d,long e,long f,long g,long h){return (L2){N8*10+h,h};}
L2 h7(long a,long b,long c,long d,long e,long f,long g){return (L2){N8,g};}
D3 k8(long a,long b,long c,long d,long e,long f,long g,long h,double x){return (D3){x,h,a};}
int va(char*o,const char*f,...){va_list l;va_start(l,f);int n=vsprintf(o,f,l);va_end(l);return n;}
#include <stdbool.h>
typedef struct { float x, y, z; } F3;
typedef double Narrow(long, long, long, long, long, long, long, long, char, short, int, bool, long, unsigned char, int);
typedef double Floats(double, double, double, double, double, double, double, double, float, float, double, float, int);
typedef double Mixed(int, int, int, int, int, int, int, double, double, double, double, double, double, double, F3, int, signed char, float, unsigned short);
double narrow(long a, long b, long c, long d, long e, long f, long g, long h, char i, short j, int k, bool l, long m, unsigned char n, int o) { return a + b + c + d + e + f + g + h + i * 2 + j * 3 + k * 5 + l * 7 + m * 11 + n * 13 + o * 17; }
double floats(double a, double b, double c, double d, double e, double f, double g, double h, float i, float j, double k, float l, int m) { return a + b + c + d + e + f + g + h + i * 2 + j * 3 + k * 5 + l * 7 + m * 11; }
double mixed(int a, int b, int c, int d, int e, int f, int g, double h, double i, double j, double k, double l, double m, double n, F3 o, int p, signed char q, float r, unsigned short s) { return a + b + c + d + e + f + g + h + i + j + k + l + m + n + o.x * 2 + o.y * 3 + o.z * 5 + p * 7 + q * 11 + r * 13 + s * 17; }
int check_callbacks(Narrow *n, Floats *f, Mixed *m) {
    F3 v = {1.5f, 2.5f, 3.5f};
    return (n(1, 2, 3, 4, 5, 6, 7, 8, -9, -1000, 70000, true, 1L << 33, 250, -5) != narrow(1, 2, 3, 4, 5, 6, 7, 8, -9, -1000, 70000, true, 1L << 33, 250, -5))
        + 2 * (f(1, 2, 3, 4, 5, 6, 7, 8, 1.5f, 2.5f, 3.5, 4.5f, -3) != floats(1, 2, 3, 4, 5, 6, 7, 8, 1.5f, 2.5f, 3.5, 4.5f, -3))
        + 4 * (m(1, 2, 3, 4, 5, 6, 7, 1, 2, 3, 4, 5, 6, 7, v, 9, -8, 2.5f, 60000) != mixed(1, 2, 3, 4, 5, 6, 7, 1, 2, 3, 4, 5, 6, 7, v, 9, -8, 2.5f, 60000));
}
