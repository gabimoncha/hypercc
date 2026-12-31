// Sizes, alignments and member positions of standard classes, as data.
#include <array>
#include <atomic>
#include <bitset>

#include <complex>
#include <deque>
#include <exception>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>
struct E {}; struct Del { void operator()(int*) const {} }; struct NV { NV(); int a; char b; };
template <class T> struct Tail : T { char c; };
#define T(...) sizeof(__VA_ARGS__), alignof(__VA_ARGS__), sizeof(Tail<__VA_ARGS__>)
extern const unsigned long layout[] = {
    T(std::string), T(std::wstring), T(std::string_view), T(std::vector<int>), T(std::vector<bool>), T(std::vector<std::string>),
    T(std::unique_ptr<int>), T(std::unique_ptr<int[]>), T(std::unique_ptr<int, Del>), T(std::unique_ptr<int, void (*)(int*)>),
    T(std::shared_ptr<int>), T(std::weak_ptr<int>), T(std::enable_shared_from_this<int>), T(std::function<void()>),
    T(std::function<int(std::string)>), T(std::map<int, int>), T(std::map<std::string, int>), T(std::set<int>), T(std::multimap<char, int>),
    T(std::unordered_map<int, int>), T(std::unordered_map<std::string, std::string>), T(std::list<int>), T(std::deque<int>),
    T(std::optional<int>), T(std::optional<std::string>), T(std::optional<char>), T(std::variant<int, std::string>), T(std::variant<char, bool>),
    T(std::pair<int, char>), T(std::pair<E, int>), T(std::tuple<int, char, double>), T(std::tuple<E, int>), T(std::tuple<E, E>),
    T(std::array<int, 3>), T(std::array<int, 0>), T(std::span<int>), T(std::span<int, 4>), T(std::bitset<65>), T(std::complex<float>),
    T(std::mutex), T(std::recursive_mutex), T(std::once_flag), T(std::thread), T(std::atomic<int>), T(std::atomic<bool>),
    T(std::exception), T(std::bad_alloc), T(std::exception_ptr),
    T(std::pair<NV, char>), T(std::tuple<NV, char>), T(std::optional<NV>),
};
extern const unsigned long layout_count = sizeof(layout) / sizeof(*layout);
