#import <Foundation/Foundation.h>
#include <math.h>
#include <fcntl.h>
#include <pthread.h>
#include <errno.h>
int run(void) {
  int bad = 0; char path[] = "/tmp/hypercc-objc.XXXXXX"; int fd = mkstemp(path); FILE *f = fdopen(fd, "w+");
  bad += fprintf(f, "%d-%s-%.2f", 12, "ab", 2.5) != 10; bad += fflush(f) != 0; bad += fwrite("xyz", 1, 3, f) != 3; fputc('!', f); rewind(f);
  char b[64] = {0}; bad += fread(b, 1, 63, f) != 14; bad += strcmp(b, "12-ab-2.50xyz!") != 0; fclose(f); unlink(path);
  errno = 0; bad += open("/no/such", O_RDONLY) != -1 || errno != ENOENT;
  char *d = strdup("dup"); bad += strlen(d) != 3; d = (char *)realloc(d, 100); strcat(d, "x"); bad += memcmp(d, "dupx", 5) != 0; free(d);
  double x = strtod("1.25", NULL); bad += fabs(sin(x) * sin(x) + cos(x) * cos(x) - 1) > 1e-12; bad += lround(floor(2.7)) != 2;
  static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; bad += pthread_mutex_lock(&m) || pthread_mutex_unlock(&m);
  int v[4] = {3, 1, 2, 0}; long s = 0; for (int i = 0; i < 4; ++i) s += v[i]; bad += s != 6; bad += atoi("77") != 77; printf("libc %d\n", bad); fprintf(stderr, "%s", "");
  return bad;
}
