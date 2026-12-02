#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ob::detail {

// Hash mapa id -> ukazatel s otevřenou adresací a lineárním zkoušením.
//
// Proti std::unordered_map nemá žádnou alokaci na prvek a dotaz obvykle sáhne
// jen do jedné cache line. Mazání používá zpětný posun (backward shift), takže
// nevznikají „náhrobky“ a výkon se časem nezhoršuje. Prázdný slot poznáme
// podle value == nullptr, klíč tedy může být libovolný.
template <class T>
class IdMap {
public:
    explicit IdMap(std::size_t expected = 0) { reserve(expected); }

    [[nodiscard]] T* find(std::uint64_t key) const noexcept {
        if (size_ == 0) return nullptr;
        for (std::size_t i = home(key);; i = (i + 1) & mask_) {
            const Slot& s = slots_[i];
            if (s.value == nullptr) return nullptr;
            if (s.key == key) return s.value;
        }
    }

    [[nodiscard]] bool contains(std::uint64_t key) const noexcept { return find(key) != nullptr; }

    // Vloží nový klíč; volající zaručuje, že v mapě ještě není.
    void insert(std::uint64_t key, T* value) {
        if ((size_ + 1) * 10 > slots_.size() * 7) grow();
        std::size_t i = home(key);
        while (slots_[i].value != nullptr) i = (i + 1) & mask_;
        slots_[i] = {key, value};
        ++size_;
    }

    bool erase(std::uint64_t key) noexcept {
        if (size_ == 0) return false;
        std::size_t i = home(key);
        while (true) {
            if (slots_[i].value == nullptr) return false;
            if (slots_[i].key == key) break;
            i = (i + 1) & mask_;
        }
        // Zpětný posun: prvky za dírou, které by ji při hledání přeskočily, posuneme do ní.
        std::size_t hole = i;
        for (std::size_t j = (hole + 1) & mask_; slots_[j].value != nullptr; j = (j + 1) & mask_) {
            const std::size_t want = home(slots_[j].key);
            // Prvek na j smí do díry, jen když jeho domovská pozice neleží v (hole, j].
            const bool between =
                hole <= j ? (hole < want && want <= j) : (hole < want || want <= j);
            if (!between) {
                slots_[hole] = slots_[j];
                hole = j;
            }
        }
        slots_[hole] = {};
        --size_;
        return true;
    }

    void reserve(std::size_t expected) {
        std::size_t cap = 16;
        while (cap * 7 < expected * 10) cap *= 2;
        if (cap > slots_.size()) rehash(cap);
    }

    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

private:
    struct Slot {
        std::uint64_t key = 0;
        T* value = nullptr;
    };

    [[nodiscard]] std::size_t home(std::uint64_t key) const noexcept {
        // Fibonacciho hashování: násobení zlatým řezem a horní bity.
        return static_cast<std::size_t>((key * 0x9E3779B97F4A7C15ULL) >> shift_);
    }

    void grow() { rehash(slots_.empty() ? 16 : slots_.size() * 2); }

    void rehash(std::size_t capacity) {
        std::vector<Slot> old = std::move(slots_);
        slots_.assign(capacity, Slot{});
        mask_ = capacity - 1;
        shift_ = 64;
        for (std::size_t c = capacity; c > 1; c >>= 1) --shift_;
        size_ = 0;
        for (const Slot& s : old) {
            if (s.value != nullptr) insert(s.key, s.value);
        }
    }

    std::vector<Slot> slots_;
    std::size_t mask_ = 0;
    unsigned shift_ = 64;
    std::size_t size_ = 0;
};

}  // namespace ob::detail
