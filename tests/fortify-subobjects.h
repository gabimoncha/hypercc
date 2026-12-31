// Included by the native C and C++ fortification probes.
struct Inner { int a; char d[4]; };
struct Outer { int x; struct Inner in; int z; };
struct UnionOuter { union { char c[4]; char other[12]; } u; int z; };
struct Tail { struct Inner items[2]; };
static struct Outer storage;

__attribute__((noinline)) static int nested_copy(
    int op, const char *src, struct Outer *p, struct UnionOuter *q, struct Tail *t) {
    if (op == 9) {
        strcpy(p->in.d, src);
        return p->in.d[0];
    }
    if (op == 10) {
        strcpy(q->u.c, src);
        return q->u.c[0];
    }
    if (op == 11) {
        strcpy(((struct Inner *)&storage)->d, src);
        return ((struct Inner *)&storage)->d[0];
    }
    strcpy(t->items[0].d, src);
    return t->items[0].d[0];
}

static int subobjects(int op, const char *src) {
    struct Outer outer;
    struct UnionOuter container;
    struct Tail tail;
    return nested_copy(op, src, &outer, &container, &tail);
}
