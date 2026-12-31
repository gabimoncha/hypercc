// MIT License, see LICENSE
// C++ declarations shared by hypercc and an NDK Clang peer. No extern "C".
#pragma once
#include <memory>
#include <string>
#include <vector>

namespace hyper {

struct Point { float x, y, z; };
struct Track {  // counts constructions in whichever compiler built the object
    int id;
    int* gone;
    ~Track() { ++*gone; }
};
struct Shape : std::enable_shared_from_this<Shape> {
    int sides = 0;
};
struct Record {
    char tag;
    std::string name;
    std::vector<int> ids;
    std::vector<Point> points;
    std::vector<std::string> words;
    std::vector<std::vector<short>> rows;
    std::vector<bool> flags;
    std::shared_ptr<const Record> parent;
    std::weak_ptr<Shape> shape;
    bool last;
};

unsigned long checksum(const Record& r);
void fill(Record& r, int seed);
void extend(Record& r, int count);
void clear(Record& r);
bool same(const std::string& a, const std::string& b);
int order(const std::string& a, const std::string& b);
void append(std::string& s, const char* text, unsigned long n);
void grow(std::vector<int>& v, int count);
void splice(std::vector<std::string>& v, unsigned long at, const std::string& s);
void share(const std::shared_ptr<Track>& from, std::shared_ptr<Track>& to);
void make(std::shared_ptr<Track>& to, int kind, int id, int* gone);
void drop(std::shared_ptr<Track>& p);
bool revive(const std::weak_ptr<Track>& w, std::shared_ptr<Track>& to);
void watch(const std::shared_ptr<Track>& p, std::weak_ptr<Track>& to);
void forget(std::weak_ptr<Track>& w);
long owners(const std::shared_ptr<Track>& p);
void self(Shape& s, std::shared_ptr<Shape>& to);
void adopt(std::shared_ptr<Shape>& to, int sides);
int churn(const std::shared_ptr<Track>& p, int rounds);
void layout(unsigned long* out, unsigned long count);

}  // namespace hyper

#include <cstddef>
#pragma clang diagnostic ignored "-Winvalid-offsetof"
// Both compilers expand this list. The peer compares the two results.
#define HYPER_LAYOUT(X)                                                                               \
    X(sizeof(std::string)) X(alignof(std::string)) X(sizeof(std::vector<int>)) X(alignof(std::vector<int>)) \
    X(sizeof(std::shared_ptr<int>)) X(sizeof(std::weak_ptr<int>)) X(sizeof(std::unique_ptr<int>))     \
    X(sizeof(hyper::Shape)) X(offsetof(hyper::Shape, sides)) X(sizeof(hyper::Record)) X(alignof(hyper::Record)) \
    X(offsetof(hyper::Record, name)) X(offsetof(hyper::Record, ids)) X(offsetof(hyper::Record, points)) \
    X(offsetof(hyper::Record, words)) X(offsetof(hyper::Record, rows)) X(offsetof(hyper::Record, parent)) \
    X(sizeof(std::vector<bool>)) X(offsetof(hyper::Record, flags))                                    \
    X(offsetof(hyper::Record, shape)) X(offsetof(hyper::Record, last))
