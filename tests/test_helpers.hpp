#pragma once

#include <gtest/gtest.h>

#include <ostream>
#include <vector>

#include "orderbook/order_book.hpp"

namespace ob {

// Hezčí výpis při selhání porovnání.
inline void PrintTo(const Trade& t, std::ostream* os) {
    *os << "Trade{taker=" << t.taker << " maker=" << t.maker << " " << to_string(t.taker_side)
        << " " << t.qty << "@" << t.price << "}";
}
inline void PrintTo(const ExecReport& r, std::ostream* os) {
    *os << "ExecReport{" << to_string(r.status) << " filled=" << r.filled
        << " resting=" << r.resting << " reason=" << to_string(r.reason) << "}";
}
inline void PrintTo(const LevelInfo& l, std::ostream* os) {
    *os << "Level{" << l.qty << "@" << l.price << " n=" << l.orders << "}";
}
inline void PrintTo(const OrderInfo& o, std::ostream* os) {
    *os << "Order{" << o.id << " " << to_string(o.side) << " " << o.qty << "@" << o.price << "}";
}

}  // namespace ob

namespace ob::test {

inline NewOrder limit(OrderId id, Side side, Price price, Quantity qty,
                      TimeInForce tif = TimeInForce::GTC) {
    return {id, side, OrderType::Limit, tif, price, qty};
}

inline NewOrder market(OrderId id, Side side, Quantity qty, TimeInForce tif = TimeInForce::IOC) {
    return {id, side, OrderType::Market, tif, 0, qty};
}

// Kniha, která po každé operaci ověří invarianty a sbírá obchody poslední operace.
class Book {
public:
    ExecReport submit(const NewOrder& o) {
        trades.clear();
        const ExecReport r = book.submit(o, trades);
        book.check_invariants();
        return r;
    }

    ExecReport modify(OrderId id, Price price, Quantity qty) {
        trades.clear();
        const ExecReport r = book.modify(id, price, qty, trades);
        book.check_invariants();
        return r;
    }

    bool cancel(OrderId id) {
        const bool ok = book.cancel(id);
        book.check_invariants();
        return ok;
    }

    OrderBook book;
    std::vector<Trade> trades;
};

}  // namespace ob::test
