// ob_bench: měření propustnosti a latence párovacího enginu.
//
//   ob_bench [počet operací]   (výchozí 2 000 000)
//
// Toky příkazů se vygenerují předem, měří se jen práce knihy. Výstup je
// markdown tabulka, v CI se přidává do souhrnu běhu.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "orderbook/order_book.hpp"

namespace {

using Clock = std::chrono::steady_clock;

enum class OpKind : std::uint8_t { Add, Cancel, Modify };

struct Op {
    OpKind kind = OpKind::Add;
    ob::NewOrder order;
};

// Zabrání překladači vyhodit „nepoužité“ výsledky.
std::uint64_t g_sink = 0;

struct Result {
    std::string name;
    std::size_t ops = 0;
    double seconds = 0;
};

std::vector<Op> passive_adds(std::size_t n, std::mt19937_64& rng) {
    std::uniform_int_distribution<int> offset(1, 200);
    std::uniform_int_distribution<ob::Quantity> qty(1, 100);
    std::vector<Op> ops;
    ops.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const bool buy = (i & 1U) == 0;
        const ob::Price price = 100'000 + (buy ? -offset(rng) : offset(rng));
        ops.push_back({OpKind::Add,
                       {i + 1, buy ? ob::Side::Buy : ob::Side::Sell, ob::OrderType::Limit,
                        ob::TimeInForce::GTC, price, qty(rng)}});
    }
    return ops;
}

// Realistický mix: většina příkazů jsou pasivní limity a jejich rušení,
// menší část agresivní příkazy, které obchodují.
std::vector<Op> mixed_flow(std::size_t n, std::mt19937_64& rng) {
    std::uniform_int_distribution<int> pct(0, 99);
    std::uniform_int_distribution<int> offset(1, 30);
    std::uniform_int_distribution<ob::Quantity> qty(1, 100);
    std::vector<Op> ops;
    ops.reserve(n);
    std::vector<ob::OrderId> live;
    live.reserve(n);
    ob::Price mid = 100'000;
    ob::OrderId next_id = 1;

    while (ops.size() < n) {
        if (pct(rng) == 0) mid += pct(rng) < 50 ? -1 : 1;  // pomalý drift středu
        const int roll = pct(rng);
        const bool buy = pct(rng) < 50;
        const ob::Side side = buy ? ob::Side::Buy : ob::Side::Sell;

        if (roll < 50 || live.empty()) {  // pasivní limit
            const ob::Price price = mid + (buy ? -offset(rng) : offset(rng));
            ops.push_back(
                {OpKind::Add,
                 {next_id, side, ob::OrderType::Limit, ob::TimeInForce::GTC, price, qty(rng)}});
            live.push_back(next_id++);
        } else if (roll < 75) {  // cancel náhodného dřívějšího příkazu
            std::uniform_int_distribution<std::size_t> pick(0, live.size() - 1);
            const std::size_t k = pick(rng);
            ops.push_back({OpKind::Cancel, {live[k], side, {}, {}, 0, 0}});
            live[k] = live.back();
            live.pop_back();
        } else if (roll < 85) {  // modify
            std::uniform_int_distribution<std::size_t> pick(0, live.size() - 1);
            const ob::Price price = mid + (buy ? -offset(rng) : offset(rng));
            ops.push_back({OpKind::Modify, {live[pick(rng)], side, {}, {}, price, qty(rng)}});
        } else {  // agresivní: IOC limit přes střed, market nebo FOK
            const int kind = pct(rng);
            ob::NewOrder o{
                next_id++,   side, ob::OrderType::Limit, ob::TimeInForce::IOC, mid + (buy ? 5 : -5),
                qty(rng) * 2};
            if (kind < 20) {
                o.type = ob::OrderType::Market;
            } else if (kind < 35) {
                o.tif = ob::TimeInForce::FOK;
            }
            ops.push_back({OpKind::Add, o});
        }
    }
    return ops;
}

inline void apply(ob::OrderBook& book, const Op& op, std::vector<ob::Trade>& trades) {
    trades.clear();
    switch (op.kind) {
        case OpKind::Add:
            g_sink += static_cast<std::uint64_t>(book.submit(op.order, trades).filled);
            break;
        case OpKind::Cancel:
            g_sink += book.cancel(op.order.id) ? 1U : 0U;
            break;
        case OpKind::Modify:
            g_sink += static_cast<std::uint64_t>(
                book.modify(op.order.id, op.order.price, op.order.qty, trades).resting);
            break;
    }
    g_sink += trades.size();
}

double run(ob::OrderBook& book, const std::vector<Op>& ops) {
    std::vector<ob::Trade> trades;
    trades.reserve(256);
    const auto start = Clock::now();
    for (const Op& op : ops) apply(book, op, trades);
    return std::chrono::duration<double>(Clock::now() - start).count();
}

void print_row(const Result& r) {
    std::printf("| %s | %zu | %.1f | %.2f | %.0f |\n", r.name.c_str(), r.ops, r.seconds * 1e3,
                static_cast<double>(r.ops) / r.seconds / 1e6,
                r.seconds * 1e9 / static_cast<double>(r.ops));
}

}  // namespace

int main(int argc, char** argv) {
    const std::size_t n = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 2'000'000;
    std::mt19937_64 rng(2026);
    std::vector<Result> results;

    // 1) vkládání bez křížení a 2) rušení všech příkazů v náhodném pořadí
    {
        const auto adds = passive_adds(n, rng);
        std::vector<Op> cancels;
        cancels.reserve(n);
        for (const Op& op : adds) cancels.push_back({OpKind::Cancel, op.order});
        std::shuffle(cancels.begin(), cancels.end(), rng);

        ob::OrderBook book(n);
        results.push_back({"vložení limit příkazu (bez obchodu)", n, run(book, adds)});
        results.push_back({"cancel (náhodné pořadí)", n, run(book, cancels)});
    }

    // 3) smíšený tok s obchody
    const auto mixed = mixed_flow(n, rng);
    {
        ob::OrderBook book(n);
        results.push_back({"smíšený tok (50 % limit, 25 % cancel, 10 % modify, 15 % agresivní)", n,
                           run(book, mixed)});
    }

    // 4) latence jednotlivých operací ve smíšeném toku
    std::vector<std::uint32_t> latencies;
    latencies.reserve(n);
    {
        ob::OrderBook book(n);
        std::vector<ob::Trade> trades;
        trades.reserve(256);
        for (const Op& op : mixed) {
            const auto t0 = Clock::now();
            apply(book, op, trades);
            const auto t1 = Clock::now();
            latencies.push_back(static_cast<std::uint32_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
        }
    }
    std::sort(latencies.begin(), latencies.end());
    auto pct = [&](double p) {
        const auto idx = static_cast<std::size_t>(p * static_cast<double>(latencies.size() - 1));
        return latencies[idx];
    };

    std::printf("### Benchmark párovacího enginu\n\n");
    std::printf("| scénář | operací | čas [ms] | Mops/s | ns/op |\n");
    std::printf("|---|---:|---:|---:|---:|\n");
    for (const Result& r : results) print_row(r);
    std::printf("\nLatence jedné operace ve smíšeném toku (včetně měření času): ");
    std::printf("p50 %u ns, p99 %u ns, p99.9 %u ns, max %u ns\n", pct(0.50), pct(0.99), pct(0.999),
                latencies.back());
    std::printf("\n<sub>kontrolní součet %llu</sub>\n", static_cast<unsigned long long>(g_sink));
    return 0;
}
