#include "orderbook/order_book.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>

namespace ob {

std::string_view to_string(Side s) noexcept {
    return s == Side::Buy ? "BUY" : "SELL";
}

std::string_view to_string(OrderStatus s) noexcept {
    switch (s) {
        case OrderStatus::Resting:
            return "RESTING";
        case OrderStatus::Filled:
            return "FILLED";
        case OrderStatus::Cancelled:
            return "CANCELLED";
        case OrderStatus::Killed:
            return "KILLED";
        case OrderStatus::Rejected:
            return "REJECTED";
    }
    return "?";
}

std::string_view to_string(RejectReason r) noexcept {
    switch (r) {
        case RejectReason::None:
            return "NONE";
        case RejectReason::DuplicateId:
            return "DUPLICATE_ID";
        case RejectReason::InvalidQuantity:
            return "INVALID_QUANTITY";
        case RejectReason::InvalidPrice:
            return "INVALID_PRICE";
        case RejectReason::UnknownOrder:
            return "UNKNOWN_ORDER";
    }
    return "?";
}

namespace {

ExecReport rejected(RejectReason reason) {
    return {OrderStatus::Rejected, 0, 0, reason};
}

// Kříží cena hladiny limit příchozího příkazu?
bool crosses(Side taker_side, Price level_price, Price limit) noexcept {
    return taker_side == Side::Buy ? level_price <= limit : level_price >= limit;
}

}  // namespace

OrderBook::OrderBook(std::size_t expected_orders) : orders_(expected_orders) {}

ExecReport OrderBook::submit(const NewOrder& order, std::vector<Trade>& trades) {
    if (order.qty <= 0) return rejected(RejectReason::InvalidQuantity);
    const bool is_market = order.type == OrderType::Market;
    if (!is_market && order.price <= 0) return rejected(RejectReason::InvalidPrice);
    if (orders_.contains(order.id)) return rejected(RejectReason::DuplicateId);

    const Price limit = !is_market                ? order.price
                        : order.side == Side::Buy ? std::numeric_limits<Price>::max()
                                                  : std::numeric_limits<Price>::min();

    if (order.tif == TimeInForce::FOK && available(order.side, limit, order.qty) < order.qty) {
        return {OrderStatus::Killed, 0, 0, RejectReason::None};
    }

    const Quantity remaining = match(order.id, order.side, limit, order.qty, trades);
    const Quantity filled = order.qty - remaining;

    if (remaining == 0) return {OrderStatus::Filled, filled, 0, RejectReason::None};
    // Market příkaz nikdy neleží v knize, IOC zbytek zahodí.
    if (is_market || order.tif != TimeInForce::GTC) {
        return {OrderStatus::Cancelled, filled, 0, RejectReason::None};
    }
    rest(order.id, order.side, order.price, remaining);
    return {OrderStatus::Resting, filled, remaining, RejectReason::None};
}

bool OrderBook::cancel(OrderId id) {
    Order* order = orders_.find(id);
    if (order == nullptr) return false;
    orders_.erase(id);
    erase_order(order);
    return true;
}

ExecReport OrderBook::modify(OrderId id, Price new_price, Quantity new_qty,
                             std::vector<Trade>& trades) {
    Order* order = orders_.find(id);
    if (order == nullptr) return rejected(RejectReason::UnknownOrder);
    if (new_qty < 0) return rejected(RejectReason::InvalidQuantity);
    if (new_price <= 0) return rejected(RejectReason::InvalidPrice);

    if (new_qty == 0) {
        cancel(id);
        return {OrderStatus::Cancelled, 0, 0, RejectReason::None};
    }

    if (new_price == order->price && new_qty <= order->qty) {
        // Jen snížení množství: příkaz zůstává na svém místě ve frontě.
        order->level->total -= order->qty - new_qty;
        order->qty = new_qty;
        return {OrderStatus::Resting, 0, new_qty, RejectReason::None};
    }

    const Side side = order->side;
    cancel(id);
    return submit({id, side, OrderType::Limit, TimeInForce::GTC, new_price, new_qty}, trades);
}

Quantity OrderBook::match(OrderId taker, Side side, Price limit, Quantity qty,
                          std::vector<Trade>& trades) {
    LevelIndex& opposite_book = book(opposite(side));
    while (qty > 0 && !opposite_book.empty()) {
        Level* level = side == Side::Buy ? opposite_book.begin()->second
                                         : std::prev(opposite_book.end())->second;
        if (!crosses(side, level->price, limit)) break;

        while (qty > 0 && level->head != nullptr) {
            Order* maker = level->head;
            const Quantity q = std::min(qty, maker->qty);
            trades.push_back({taker, maker->id, side, level->price, q});
            qty -= q;
            maker->qty -= q;
            level->total -= q;
            if (maker->qty == 0) {
                orders_.erase(maker->id);
                unlink(maker);
                order_pool_.release(maker);
            }
        }
        if (level->head == nullptr) remove_level(level);
    }
    return qty;
}

Quantity OrderBook::available(Side taker_side, Price limit, Quantity wanted) const {
    const LevelIndex& opposite_book = book(opposite(taker_side));
    Quantity sum = 0;
    auto visit = [&](const Level* level) {
        if (!crosses(taker_side, level->price, limit)) return false;
        sum += level->total;
        return sum < wanted;
    };
    if (taker_side == Side::Buy) {
        for (auto it = opposite_book.begin(); it != opposite_book.end(); ++it) {
            if (!visit(it->second)) break;
        }
    } else {
        for (auto it = opposite_book.rbegin(); it != opposite_book.rend(); ++it) {
            if (!visit(it->second)) break;
        }
    }
    return sum;
}

void OrderBook::rest(OrderId id, Side side, Price price, Quantity qty) {
    LevelIndex& levels = book(side);
    auto [pos, inserted] = levels.try_emplace(price, nullptr);
    if (inserted) {
        Level* fresh = level_pool_.acquire();
        *fresh = Level{};
        fresh->price = price;
        fresh->side = side;
        fresh->pos = pos;
        pos->second = fresh;
    }
    Level* level = pos->second;

    Order* order = order_pool_.acquire();
    *order = Order{id, price, qty, side, level->tail, nullptr, level};
    if (level->tail != nullptr) {
        level->tail->next = order;
    } else {
        level->head = order;
    }
    level->tail = order;
    level->total += qty;
    ++level->count;
    orders_.insert(id, order);
}

void OrderBook::unlink(Order* order) noexcept {
    Level* level = order->level;
    if (order->prev != nullptr) {
        order->prev->next = order->next;
    } else {
        level->head = order->next;
    }
    if (order->next != nullptr) {
        order->next->prev = order->prev;
    } else {
        level->tail = order->prev;
    }
    level->total -= order->qty;
    --level->count;
    order->prev = order->next = nullptr;
    order->level = nullptr;
}

void OrderBook::remove_level(Level* level) {
    book(level->side).erase(level->pos);
    level_pool_.release(level);
}

void OrderBook::erase_order(Order* order) {
    Level* level = order->level;
    unlink(order);
    if (level->count == 0) remove_level(level);
    order_pool_.release(order);
}

std::optional<Price> OrderBook::best_bid() const {
    if (bids_.empty()) return std::nullopt;
    return std::prev(bids_.end())->first;
}

std::optional<Price> OrderBook::best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
}

std::size_t OrderBook::level_count(Side side) const noexcept {
    return book(side).size();
}

std::vector<LevelInfo> OrderBook::depth(Side side, std::size_t max_levels) const {
    const LevelIndex& levels = book(side);
    const std::size_t n = max_levels == 0 ? levels.size() : std::min(max_levels, levels.size());
    std::vector<LevelInfo> out;
    out.reserve(n);
    auto push = [&](const Level* level) {
        out.push_back({level->price, level->total, level->count});
    };
    if (side == Side::Buy) {
        for (auto it = levels.rbegin(); it != levels.rend() && out.size() < n; ++it)
            push(it->second);
    } else {
        for (auto it = levels.begin(); it != levels.end() && out.size() < n; ++it) push(it->second);
    }
    return out;
}

std::vector<OrderInfo> OrderBook::orders_at(Side side, Price price) const {
    std::vector<OrderInfo> out;
    const LevelIndex& levels = book(side);
    const auto it = levels.find(price);
    if (it == levels.end()) return out;
    for (const Order* o = it->second->head; o != nullptr; o = o->next) {
        out.push_back({o->id, o->side, o->price, o->qty});
    }
    return out;
}

std::optional<OrderInfo> OrderBook::find(OrderId id) const {
    const Order* o = orders_.find(id);
    if (o == nullptr) return std::nullopt;
    return OrderInfo{o->id, o->side, o->price, o->qty};
}

void OrderBook::check_invariants() const {
    auto fail = [](const std::string& what) { throw std::logic_error("invariant: " + what); };

    std::size_t seen_orders = 0;
    for (const Side side : {Side::Buy, Side::Sell}) {
        const LevelIndex& levels = book(side);
        for (auto it = levels.begin(); it != levels.end(); ++it) {
            const Level* level = it->second;
            if (level == nullptr) fail("hladina bez objektu");
            if (level->price != it->first) fail("cena hladiny nesedí s klíčem");
            if (level->side != side) fail("hladina na špatné straně");
            if (level->pos != it) fail("uložený iterátor hladiny je neplatný");
            if (level->head == nullptr || level->count == 0)
                fail("prázdná hladina zůstala v knize");

            Quantity total = 0;
            std::uint32_t count = 0;
            const Order* prev = nullptr;
            for (const Order* o = level->head; o != nullptr; o = o->next) {
                if (o->prev != prev) fail("rozbitý odkaz prev");
                if (o->level != level) fail("příkaz ukazuje na jinou hladinu");
                if (o->price != level->price || o->side != side) fail("příkaz na špatné hladině");
                if (o->qty <= 0) fail("příkaz s nekladným množstvím");
                if (orders_.find(o->id) != o) fail("příkaz chybí v indexu id");
                total += o->qty;
                ++count;
                prev = o;
            }
            if (level->tail != prev) fail("tail neukazuje na poslední příkaz");
            if (total != level->total) fail("součet množství hladiny nesedí");
            if (count != level->count) fail("počet příkazů hladiny nesedí");
            seen_orders += count;
        }
    }
    if (seen_orders != orders_.size()) fail("index id obsahuje příkazy mimo knihu");
    if (order_pool_.live() != orders_.size()) fail("únik v poolu příkazů");
    if (level_pool_.live() != bids_.size() + asks_.size()) fail("únik v poolu hladin");
    const auto bid = best_bid();
    const auto ask = best_ask();
    if (bid && ask && *bid >= *ask) fail("překřížená kniha");
}

}  // namespace ob
