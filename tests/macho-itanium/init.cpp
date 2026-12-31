// Dynamic initialization, static locals and destruction at exit.
#include "init.h"
#include <map>
Trace::Trace(const char* n) : name(n) { journal += "+" + name; }
Trace::~Trace() { finish(name.c_str()); }
std::string journal;
static Trace first("first");
static const std::map<std::string, int> table = {{"a", 1}, {"b", 2}};
int computed = int(table.size()) * 21;
Trace pair[2] = {Trace("p0"), Trace("p1")};
int look(const char* k) { auto it = table.find(k); return it == table.end() ? -1 : it->second; }
Trace& lazy(int n) { static Trace t((construct(), n ? "lazy1" : "lazy0")); return t; }
