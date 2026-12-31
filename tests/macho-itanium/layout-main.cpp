#include <cstdio>
extern const unsigned long layout[], layout_count;
int main() { for (unsigned long i = 0; i < layout_count; ++i) std::printf("%lu%s", layout[i], i % 3 == 2 ? "\n" : " "); }
