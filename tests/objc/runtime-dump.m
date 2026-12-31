// Prints everything the runtime knows about the classes of a dylib.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <dlfcn.h>
static int cmp(const void *a, const void *b) { return strcmp(*(char **)a, *(char **)b); }
static void show(char **l, unsigned n) { qsort(l, n, sizeof *l, cmp); for (unsigned i = 0; i < n; i++) printf("  %s\n", l[i]); }
static void methods(Class c, const char *k) { unsigned n; Method *m = class_copyMethodList(c, &n); char *l[200]; for (unsigned i = 0; i < n; i++) asprintf(&l[i], "%s%s %s", k, sel_getName(method_getName(m[i])), method_getTypeEncoding(m[i])); show(l, n); }
static void props(objc_property_t *p, unsigned n) { char *l[200]; for (unsigned i = 0; i < n; i++) asprintf(&l[i], "@%s %s", property_getName(p[i]), property_getAttributes(p[i])); show(l, n); }
int main(int c, char **v) {
  void *h = dlopen(v[1], RTLD_NOW); if (!h) { puts(dlerror()); return 1; }
  unsigned n; const char *img = NULL;
  Dl_info di; Class first = NSClassFromString(@(v[2])); dladdr((__bridge void *)first, &di); img = di.dli_fname;
  const char **names = objc_copyClassNamesForImage(img, &n); qsort(names, n, sizeof *names, cmp);
  for (unsigned i = 0; i < n; i++) {
    Class x = objc_getClass(names[i]); unsigned m;
    printf("class %s : %s size %zu\n", names[i], class_getName(class_getSuperclass(x)), class_getInstanceSize(x));
    Ivar *iv = class_copyIvarList(x, &m); for (unsigned j = 0; j < m; j++) printf("  ivar %s %s %td\n", ivar_getName(iv[j]), ivar_getTypeEncoding(iv[j]), ivar_getOffset(iv[j]));
    const uint8_t *a = class_getIvarLayout(x), *b = class_getWeakIvarLayout(x); printf("  strong"); for (; a && *a; a++) printf(" %02x", *a); printf(" weak"); for (; b && *b; b++) printf(" %02x", *b); puts("");
    methods(x, "-"); methods(object_getClass(x), "+");
    objc_property_t *p = class_copyPropertyList(x, &m); props(p, m); p = class_copyPropertyList(object_getClass(x), &m); puts("  class properties"); props(p, m);
    Protocol *__unsafe_unretained *q = class_copyProtocolList(x, &m); for (unsigned j = 0; j < m; j++) printf("  protocol %s\n", protocol_getName(q[j]));
  }
  for (int i = 3; i < c; i++) { Protocol *p = objc_getProtocol(v[i]); unsigned m; printf("protocol %s\n", v[i]); if (!p) { puts("missing"); continue; }
    for (int f = 0; f < 4; f++) { struct objc_method_description *d = protocol_copyMethodDescriptionList(p, f & 1, f >> 1, &m); char *l[200]; for (unsigned j = 0; j < m; j++) { extern const char *_protocol_getMethodTypeEncoding(Protocol *, SEL, BOOL, BOOL); asprintf(&l[j], "%d %s %s | %s", f, sel_getName(d[j].name), d[j].types, _protocol_getMethodTypeEncoding(p, d[j].name, f & 1, f >> 1)); } show(l, m); }
    objc_property_t *r = protocol_copyPropertyList(p, &m); props(r, m); }
}
