#pragma once
#include <memory>
#include <string>
#include <vector>
struct Other { float f; };
bool operator==(const Other& a, const Other& b);
struct Item { std::string name; int id; bool operator==(const Item&) const = default; };
struct List { std::vector<Item> items; std::shared_ptr<int> tag; Other o; bool operator==(const List&) const = default; };
bool same(const Item& a, const Item& b);
bool differ(const List& a, const List& b);
struct Base { int pad; virtual ~Base(); virtual int depth() const; };
struct First { long first; std::string label() const { return label_; } void set_label(const std::string& l) { label_ = l; } std::string label_; };
struct Style : Base, First {
    float width_ = 0;
    float width() const;
    void set_width(float w);
    int depth() const override;
};
bool set_width(Style& s, float w);
bool set_label(Style& s, std::string l);
int depth(Style* s);
