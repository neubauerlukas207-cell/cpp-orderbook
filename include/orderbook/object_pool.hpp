#pragma once

#include <cstddef>
#include <deque>
#include <vector>

namespace ob::detail {

// Jednoduchý pool objektů se stabilními adresami. Uvolněné objekty se recyklují
// přes free-list, takže při ustáleném provozu nevolá alokátor vůbec.
template <class T>
class ObjectPool {
public:
    T* acquire() {
        if (free_.empty()) {
            storage_.emplace_back();
            return &storage_.back();
        }
        T* p = free_.back();
        free_.pop_back();
        return p;
    }

    void release(T* p) { free_.push_back(p); }

    [[nodiscard]] std::size_t live() const noexcept { return storage_.size() - free_.size(); }
    [[nodiscard]] std::size_t capacity() const noexcept { return storage_.size(); }

private:
    std::deque<T> storage_;  // deque při push_back neinvaliduje ukazatele
    std::vector<T*> free_;
};

}  // namespace ob::detail
