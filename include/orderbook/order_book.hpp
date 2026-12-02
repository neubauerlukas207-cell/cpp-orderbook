#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "orderbook/id_map.hpp"
#include "orderbook/object_pool.hpp"
#include "orderbook/types.hpp"

namespace ob {

// Limit order book s cenově-časovou prioritou.
//
// Každá cenová hladina drží příkazy v intruzivním obousměrném seznamu (FIFO),
// hladiny jsou seřazené v std::map a id -> Order* je ve vlastní hash mapě. Díky tomu je
// cancel O(1): najít příkaz v hash mapě, vyvázat ho ze seznamu a případně
// smazat prázdnou hladinu přes uložený iterátor (amortizovaně O(1)).
class OrderBook {
public:
    explicit OrderBook(std::size_t expected_orders = 0);

    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;

    // Nový příkaz. Vzniklé obchody se připojí na konec `trades`.
    ExecReport submit(const NewOrder& order, std::vector<Trade>& trades);

    // Zruší ležící příkaz. Vrací false, když takový příkaz v knize není.
    bool cancel(OrderId id);

    // Změna ceny nebo zbývajícího množství ležícího příkazu.
    // Snížení množství při stejné ceně zachová prioritu; změna ceny nebo zvýšení
    // množství = příkaz se zruší a vloží znovu na konec fronty (a může se hned
    // zobchodovat, pokud nová cena kříží). new_qty == 0 příkaz zruší.
    ExecReport modify(OrderId id, Price new_price, Quantity new_qty, std::vector<Trade>& trades);

    [[nodiscard]] std::optional<Price> best_bid() const;
    [[nodiscard]] std::optional<Price> best_ask() const;

    // Agregovaná hloubka od nejlepší ceny; max_levels == 0 znamená všechny hladiny.
    [[nodiscard]] std::vector<LevelInfo> depth(Side side, std::size_t max_levels = 0) const;

    // Příkazy na jedné hladině v pořadí priority.
    [[nodiscard]] std::vector<OrderInfo> orders_at(Side side, Price price) const;

    [[nodiscard]] std::optional<OrderInfo> find(OrderId id) const;
    [[nodiscard]] std::size_t order_count() const noexcept { return orders_.size(); }
    [[nodiscard]] std::size_t level_count(Side side) const noexcept;
    [[nodiscard]] bool empty() const noexcept { return orders_.empty(); }

    // Ověří vnitřní konzistenci (součty hladin, odkazy v seznamech, nepřekřížená
    // kniha...). Při chybě vyhodí std::logic_error. Používají ho testy.
    void check_invariants() const;

private:
    struct Level;

    struct Order {
        OrderId id = 0;
        Price price = 0;
        Quantity qty = 0;
        Side side = Side::Buy;
        Order* prev = nullptr;
        Order* next = nullptr;
        Level* level = nullptr;
    };

    // Hodnotou mapy je ukazatel, takže hladina si může uložit vlastní iterátor.
    using LevelIndex = std::map<Price, Level*>;

    struct Level {
        Price price = 0;
        Side side = Side::Buy;
        Quantity total = 0;
        std::uint32_t count = 0;
        Order* head = nullptr;
        Order* tail = nullptr;
        LevelIndex::iterator pos{};
    };

    LevelIndex& book(Side side) noexcept { return side == Side::Buy ? bids_ : asks_; }
    const LevelIndex& book(Side side) const noexcept { return side == Side::Buy ? bids_ : asks_; }

    Quantity match(OrderId taker, Side side, Price limit, Quantity qty, std::vector<Trade>& trades);
    Quantity available(Side taker_side, Price limit, Quantity wanted) const;
    void rest(OrderId id, Side side, Price price, Quantity qty);
    void unlink(Order* order) noexcept;
    void remove_level(Level* level);
    void erase_order(Order* order);

    LevelIndex bids_;  // vzestupně, nejlepší bid je poslední prvek
    LevelIndex asks_;  // vzestupně, nejlepší ask je první prvek
    detail::IdMap<Order> orders_;
    detail::ObjectPool<Order> order_pool_;
    detail::ObjectPool<Level> level_pool_;
};

}  // namespace ob
