#include "stl.h"
namespace app {
#ifndef OTHER
std::string join(const std::vector<std::string>& parts, const std::string& by) {
    std::string r;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i) r += by;
        r += parts[i];
    }
    return r;
}
std::vector<int> squares(int n) {
    std::vector<int> v;
    for (int i = 0; i < n; ++i) v.push_back(i * i);
    return v;
}
void extend(std::vector<int>& v, std::string& log) {
    int n = int(v.size());
    v.insert(v.begin(), -1);
    for (int i = 0; i < n; ++i) v.emplace_back(v[i + 1] * 10);
    log.append(" extended ").append(std::to_string(n));
}
std::vector<int> take(std::vector<int> v, std::string s) {
    v.erase(v.begin());
    v.resize(v.size() + s.size(), s[0]);
    return v;
}
int length(const std::string* s) { return int(s->size()); }
#else
Store::Store(std::string title) : title_(std::make_shared<std::string>(std::move(title))) {}
Store::~Store() {}
void Store::add(Record r) { r.id = int(records_.size()) + 1; records_.push_back(std::move(r)); }
const Record* Store::find(const std::string& name) const {
    for (const Record& r : records_) if (r.name == name) return &r;
    return nullptr;
}
std::vector<std::string> Store::names() const {
    std::vector<std::string> v;
    for (const Record& r : records_) v.push_back(r.name);
    return v;
}
const std::vector<Record>& Store::records() const { return records_; }
std::shared_ptr<std::string> Store::title() const { return title_; }
double each(const std::vector<Record>& rs, const std::function<double(const Record&)>& f) {
    double t = 0;
    for (const Record& r : rs) t += f(r);
    return t;
}
std::function<int(int)> adder(int by) { return [by](int x) { return x + by; }; }
std::unique_ptr<Record> build(std::string name, std::vector<double> samples) {
    auto r = std::make_unique<Record>();
    r->name = name + "!", r->samples = std::move(samples), r->id = length(&r->name);
    return r;
}
#endif
}
