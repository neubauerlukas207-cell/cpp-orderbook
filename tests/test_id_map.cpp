#include <gtest/gtest.h>

#include <random>
#include <unordered_map>
#include <vector>

#include "orderbook/id_map.hpp"

namespace ob::detail {
namespace {

TEST(IdMap, BasicInsertFindErase) {
    IdMap<int> map;
    int a = 1;
    int b = 2;
    EXPECT_EQ(map.find(5), nullptr);
    EXPECT_FALSE(map.erase(5));
    map.insert(5, &a);
    map.insert(0, &b);  // klíč 0 je platný
    EXPECT_EQ(map.find(5), &a);
    EXPECT_EQ(map.find(0), &b);
    EXPECT_EQ(map.size(), 2u);
    EXPECT_TRUE(map.erase(5));
    EXPECT_FALSE(map.erase(5));
    EXPECT_EQ(map.find(5), nullptr);
    EXPECT_EQ(map.find(0), &b);
    EXPECT_EQ(map.size(), 1u);
}

TEST(IdMap, GrowsAndKeepsAllEntries) {
    IdMap<int> map;
    std::vector<int> values(10'000);
    for (std::size_t i = 0; i < values.size(); ++i) map.insert(i * 7919, &values[i]);
    EXPECT_EQ(map.size(), values.size());
    for (std::size_t i = 0; i < values.size(); ++i) ASSERT_EQ(map.find(i * 7919), &values[i]);
    EXPECT_EQ(map.find(1), nullptr);
}

// Náhodné vkládání a mazání na malém prostoru klíčů = dlouhé řetězce kolizí
// a hodně zpětných posunů. Výsledek musí odpovídat std::unordered_map.
TEST(IdMap, MatchesStdUnorderedMapUnderChurn) {
    std::mt19937_64 rng(7);
    IdMap<int> map;
    std::unordered_map<std::uint64_t, int*> model;
    std::vector<int> storage(512);
    std::uniform_int_distribution<std::uint64_t> key_dist(0, 511);

    for (int step = 0; step < 200'000; ++step) {
        const std::uint64_t key = key_dist(rng);
        if (model.contains(key)) {
            ASSERT_TRUE(map.erase(key));
            model.erase(key);
        } else {
            map.insert(key, &storage[key]);
            model.emplace(key, &storage[key]);
        }
        if (step % 997 == 0) {
            ASSERT_EQ(map.size(), model.size());
            for (std::uint64_t k = 0; k < 512; ++k) {
                const auto it = model.find(k);
                ASSERT_EQ(map.find(k), it == model.end() ? nullptr : it->second) << "klíč " << k;
            }
        }
    }
}

}  // namespace
}  // namespace ob::detail
