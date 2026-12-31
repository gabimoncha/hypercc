// MIT License, see LICENSE
#include <malloc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern void prepare(void);
extern int churn(int);
extern void collect(int*, long*);
extern int aligned(int);
extern int aliases(void);
extern int exercise(int);
extern int finish(int);
extern int escape(int);

// Make a stale reference after growth observable even with a quiet allocator.
static int poison, poisoned;
extern void __real_free(void*);
void __wrap_free(void* p) {
    if (poison && p) {
        volatile unsigned char* bytes = p;
        size_t size = malloc_usable_size(p);
        for (size_t i = 0; i < size; ++i) bytes[i] = 0xa5;
        ++poisoned;
    }
    __real_free(p);
}

enum { iterations = 250000 };
static void* worker(void* input) {
    if (churn(iterations)) return (void*)1;
    for (int i = 0; i < 128; ++i) {
        int n = (int)(intptr_t)input + i;
        if (exercise(n) != (n & 1 ? n + 1 : n - 1)) return (void*)1;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "alignment")) {
        for (int n = 1; n <= 16; n += 5) {
            int offset = aligned(n);
            if (offset) {
                fprintf(stderr, "vector size %d misaligned by %d\n", n, offset);
                return 4;
            }
        }
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "alias")) {
        poison = 1;
        int result = aliases();
        poison = 0;
        return poisoned ? result : 5;
    }
    if (argc > 1) return escape(42);
    prepare();
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i)
        if (pthread_create(&threads[i], 0, worker, (void*)(intptr_t)(1000 * i))) return 1;
    for (int i = 0; i < 4; ++i) {
        void* status;
        if (pthread_join(threads[i], &status) || status) return 2;
    }
    int counter;
    long owners;
    collect(&counter, &owners);
    printf("mutex counter %d, shared_ptr owners %ld\n", counter, owners);
    if (counter != iterations * 4 || owners != 1) return 3;
    return finish(511) != -1 || finish(512) || finish(0);
}
