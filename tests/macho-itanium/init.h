#pragma once
#include <string>
struct Trace { std::string name; explicit Trace(const char* n); ~Trace(); };
extern std::string journal;
extern int computed;
extern Trace pair[2];
int look(const char* k);
Trace& lazy(int n);
void finish(const char* name);
void construct();
