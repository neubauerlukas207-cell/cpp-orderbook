// Property test: náhodné toky příkazů se pouští souběžně do OrderBooku a do naivní
// referenční implementace. Po každé operaci se musí shodovat výsledek, obchody
// i stav knihy; v pravidelných intervalech se porovná celá hloubka a pořadí
// příkazů na každé hladině.

#include <gtest/gtest.h>

#include <random>
#include <string>
#include <tuple>

#include "reference_book.hpp"
#include "test_helpers.hpp"

namespace ob::test {
namespace {

struct Profile {
    const char* name;
    int price_spread;  // jak daleko od středu se kladou limitní ceny
    int pct_cancel;
    int pct_modify;
    int pct_aggressive;  // market / IOC / FOK
    int pct_invalid;     // nulové množství, nekladná cena, duplicitní id
    Quantity max_qty;
};

// Úzké spready = hodně obchodů, široké = hluboká kniha a víc hladin.
const Profile kProfiles[] = {
    {"tight", 3, 20, 10, 20, 3, 20},
    {"deep", 40, 25, 15, 10, 2, 100},
    {"churn", 8, 40, 25, 10, 5, 10},
    {"aggressive", 10, 10, 5, 45, 2, 50},
};

class RandomFlow {
public:
    RandomFlow(const Profile& p, std::uint64_t seed) : p_(p), rng_(seed) {}

    // Provede jednu náhodnou operaci v obou knihách a ověří shodu.
    void step(OrderBook& book, ref::ReferenceBook& reference, std::size_t i) {
        const int roll = pct();
        std::vector<Trade> got_trades;
        std::vector<Trade> want_trades;

        if (roll < p_.pct_cancel && !used_.empty()) {
            const OrderId id = pick_used();
            const bool got = book.cancel(id);
            const bool want = reference.cancel(id);
            ASSERT_EQ(got, want) << "cancel " << id << " v kroku " << i;
            return;
        }

        if (roll < p_.pct_cancel + p_.pct_modify && !used_.empty()) {
            const OrderId id = pick_used();
            const Side side = coin() ? Side::Buy : Side::Sell;
            Price price = limit_price(side);
            Quantity qty = qty_dist()(rng_);
            if (pct() < 15) qty = 0;                     // modify na nulu = cancel
            if (pct() < p_.pct_invalid) price = -price;  // neplatná cena
            if (pct() < 30) {
                // stejná cena a menší množství – test zachování priority
                if (const auto info = book.find(id)) {
                    price = info->price;
                    qty = std::max<Quantity>(1, info->qty - 1 - qty % info->qty);
                }
            }
            const auto got = book.modify(id, price, qty, got_trades);
            const auto want = reference.modify(id, price, qty, want_trades);
            ASSERT_EQ(got, want) << "modify " << id << " v kroku " << i;
            ASSERT_EQ(got_trades, want_trades) << "modify " << id << " v kroku " << i;
            return;
        }

        NewOrder o;
        o.id = pct() < p_.pct_invalid && !used_.empty() ? pick_used() : next_id_++;
        o.side = coin() ? Side::Buy : Side::Sell;
        o.qty = qty_dist()(rng_);
        o.price = limit_price(o.side);
        if (roll < p_.pct_cancel + p_.pct_modify + p_.pct_aggressive) {
            const int kind = pct();
            if (kind < 30) {
                o.type = OrderType::Market;
                o.tif = kind < 10 ? TimeInForce::FOK : TimeInForce::IOC;
            } else {
                o.tif = kind < 65 ? TimeInForce::IOC : TimeInForce::FOK;
                // agresivní limit přes střed
                o.price = mid_ + (o.side == Side::Buy ? 1 : -1) * offset(p_.price_spread);
            }
        }
        if (pct() < p_.pct_invalid) o.qty = 0;
        if (pct() < p_.pct_invalid && o.type == OrderType::Limit) o.price = 0;
        used_.push_back(o.id);

        const auto got = book.submit(o, got_trades);
        const auto want = reference.submit(o, want_trades);
        ASSERT_EQ(got, want) << "submit " << o.id << " v kroku " << i;
        ASSERT_EQ(got_trades, want_trades) << "submit " << o.id << " v kroku " << i;

        if (pct() < 2) mid_ += coin() ? 1 : -1;  // střed se pomalu posouvá
    }

private:
    int pct() { return std::uniform_int_distribution<int>(0, 99)(rng_); }
    bool coin() { return pct() < 50; }
    Price offset(int spread) {
        return std::uniform_int_distribution<Price>(0, static_cast<Price>(spread))(rng_);
    }
    std::uniform_int_distribution<Quantity> qty_dist() const {
        return std::uniform_int_distribution<Quantity>(1, p_.max_qty);
    }
    // Pasivní cena kolem středu; občas lehce přes střed, aby se i limity křížily.
    Price limit_price(Side side) {
        const Price off = offset(p_.price_spread) - 1;
        return side == Side::Buy ? mid_ - off : mid_ + off;
    }
    OrderId pick_used() {
        // častěji nedávné příkazy, které ještě nejspíš leží v knize
        const std::size_t window = std::min<std::size_t>(used_.size(), 64);
        std::uniform_int_distribution<std::size_t> d(used_.size() - window, used_.size() - 1);
        return used_[d(rng_)];
    }

    Profile p_;
    std::mt19937_64 rng_;
    Price mid_ = 1000;
    OrderId next_id_ = 1;
    std::vector<OrderId> used_;
};

void expect_same_book(const OrderBook& book, const ref::ReferenceBook& reference,
                      std::size_t step) {
    ASSERT_EQ(book.order_count(), reference.order_count()) << "krok " << step;
    for (const Side side : {Side::Buy, Side::Sell}) {
        const auto levels = book.depth(side);
        ASSERT_EQ(levels, reference.depth(side)) << to_string(side) << " v kroku " << step;
        for (const LevelInfo& level : levels) {
            ASSERT_EQ(book.orders_at(side, level.price), reference.orders_at(side, level.price))
                << "pořadí na hladině " << level.price << " v kroku " << step;
        }
    }
}

using Param = std::tuple<int, std::uint64_t>;  // (index profilu, seed)

class AgainstReference : public ::testing::TestWithParam<Param> {};

TEST_P(AgainstReference, RandomFlowMatchesNaiveImplementation) {
    const auto [profile_index, seed] = GetParam();
    const Profile& profile = kProfiles[profile_index];
    RandomFlow flow(profile, seed);
    OrderBook book;
    ref::ReferenceBook reference;

    constexpr std::size_t kSteps = 4000;
    for (std::size_t i = 0; i < kSteps; ++i) {
        ASSERT_NO_FATAL_FAILURE(flow.step(book, reference, i));
        ASSERT_NO_THROW(book.check_invariants()) << "krok " << i;
        const auto ref_bids = reference.depth(Side::Buy);
        const auto ref_asks = reference.depth(Side::Sell);
        ASSERT_EQ(book.best_bid(),
                  ref_bids.empty() ? std::nullopt : std::optional<Price>(ref_bids[0].price));
        ASSERT_EQ(book.best_ask(),
                  ref_asks.empty() ? std::nullopt : std::optional<Price>(ref_asks[0].price));
        if (i % 100 == 0) {
            ASSERT_NO_FATAL_FAILURE(expect_same_book(book, reference, i));
        }
    }
    ASSERT_NO_FATAL_FAILURE(expect_same_book(book, reference, kSteps));
}

std::string flow_name(const ::testing::TestParamInfo<Param>& param_info) {
    return std::string(kProfiles[std::get<0>(param_info.param)].name) + "_seed" +
           std::to_string(std::get<1>(param_info.param));
}

INSTANTIATE_TEST_SUITE_P(Flows, AgainstReference,
                         ::testing::Combine(::testing::Range(0, 4),
                                            ::testing::Range<std::uint64_t>(1, 9)),
                         flow_name);

// Po vyprázdnění knihy přes market příkazy nesmí zůstat nic viset.
TEST(Property, DrainingBookLeavesItEmpty) {
    std::mt19937_64 rng(99);
    OrderBook book;
    std::vector<Trade> trades;
    Quantity total = 0;
    for (OrderId id = 1; id <= 2000; ++id) {
        const Quantity qty = std::uniform_int_distribution<Quantity>(1, 50)(rng);
        const Price price = std::uniform_int_distribution<Price>(900, 1100)(rng);
        book.submit({id, Side::Sell, OrderType::Limit, TimeInForce::GTC, price, qty}, trades);
        total += qty;
    }
    const auto r =
        book.submit({5000, Side::Buy, OrderType::Market, TimeInForce::IOC, 0, total + 1}, trades);
    EXPECT_EQ(r.filled, total);
    EXPECT_EQ(trades.size(), 2000u);
    EXPECT_TRUE(book.empty());
    EXPECT_EQ(book.level_count(Side::Sell), 0u);
    // ceny obchodů neklesají – market jde od nejlepší ceny
    for (std::size_t i = 1; i < trades.size(); ++i) {
        EXPECT_LE(trades[i - 1].price, trades[i].price);
    }
    book.check_invariants();
}

}  // namespace
}  // namespace ob::test
