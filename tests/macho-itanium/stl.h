#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>
namespace app {
struct Record {
    std::string name;
    std::vector<double> samples;
    int id = 0;
};
class Store {
    std::vector<Record> records_;
    std::shared_ptr<std::string> title_;

  public:
    explicit Store(std::string title);
    ~Store();
    void add(Record r);
    const Record* find(const std::string& name) const;
    std::vector<std::string> names() const;
    const std::vector<Record>& records() const;
    std::shared_ptr<std::string> title() const;
};
std::string join(const std::vector<std::string>& parts, const std::string& by);
std::vector<int> squares(int n);
void extend(std::vector<int>& v, std::string& log);
std::vector<int> take(std::vector<int> v, std::string s);
double each(const std::vector<Record>& rs, const std::function<double(const Record&)>& f);
std::function<int(int)> adder(int by);
std::unique_ptr<Record> build(std::string name, std::vector<double> samples);
int length(const std::string* s);
}
