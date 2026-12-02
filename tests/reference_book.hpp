#pragma once

// Naivní referenční implementace pro property testy: příkazy v obyčejném vektoru,
// nejlepší protistrana se hledá lineárním průchodem. Pomalé, ale snadno ověřitelné
// okem – stejná pravidla, žádné chytré datové struktury.

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "orderbook/types.hpp"

namespace ob::ref {

class ReferenceBook {
public:
    ExecReport submit(const NewOrder& o, std::vector<Trade>& trades) {
        if (o.qty <= 0) return {OrderStatus::Rejected, 0, 0, RejectReason::InvalidQuantity};
        const bool market = o.type == OrderType::Market;
        if (!market && o.price <= 0) {
            return {OrderStatus::Rejected, 0, 0, RejectReason::InvalidPrice};
        }
        if (index_of(o.id)) return {OrderStatus::Rejected, 0, 0, RejectReason::DuplicateId};

        auto acceptable = [&](const Resting& r) {
            if (r.side == o.side) return false;
            if (market) return true;
            return o.side == Side::Buy ? r.price <= o.price : r.price >= o.price;
        };

        if (o.tif == TimeInForce::FOK) {
            Quantity sum = 0;
            for (const Resting& r : orders_) {
                if (acceptable(r)) sum += r.qty;
            }
            if (sum < o.qty) return {OrderStatus::Killed, 0, 0, RejectReason::None};
        }

        Quantity left = o.qty;
        while (left > 0) {
            // nejlepší cena, při shodě nejstarší
            std::optional<std::size_t> best;
            for (std::size_t i = 0; i < orders_.size(); ++i) {
                const Resting& r = orders_[i];
                if (!acceptable(r)) continue;
                if (!best) {
                    best = i;
                    continue;
                }
                const Resting& b = orders_[*best];
                const bool better_price =
                    o.side == Side::Buy ? r.price < b.price : r.price > b.price;
                if (better_price || (r.price == b.price && r.seq < b.seq)) best = i;
            }
            if (!best) break;
            Resting& maker = orders_[*best];
            const Quantity q = std::min(left, maker.qty);
            trades.push_back({o.id, maker.id, o.side, maker.price, q});
            left -= q;
            maker.qty -= q;
            if (maker.qty == 0) orders_.erase(orders_.begin() + static_cast<std::ptrdiff_t>(*best));
        }

        const Quantity filled = o.qty - left;
        if (left == 0) return {OrderStatus::Filled, filled, 0, RejectReason::None};
        if (market || o.tif != TimeInForce::GTC) {
            return {OrderStatus::Cancelled, filled, 0, RejectReason::None};
        }
        orders_.push_back({o.id, o.side, o.price, left, next_seq_++});
        return {OrderStatus::Resting, filled, left, RejectReason::None};
    }

    bool cancel(OrderId id) {
        const auto i = index_of(id);
        if (!i) return false;
        orders_.erase(orders_.begin() + static_cast<std::ptrdiff_t>(*i));
        return true;
    }

    ExecReport modify(OrderId id, Price price, Quantity qty, std::vector<Trade>& trades) {
        const auto i = index_of(id);
        if (!i) return {OrderStatus::Rejected, 0, 0, RejectReason::UnknownOrder};
        if (qty < 0) return {OrderStatus::Rejected, 0, 0, RejectReason::InvalidQuantity};
        if (price <= 0) return {OrderStatus::Rejected, 0, 0, RejectReason::InvalidPrice};
        if (qty == 0) {
            cancel(id);
            return {OrderStatus::Cancelled, 0, 0, RejectReason::None};
        }
        Resting& r = orders_[*i];
        if (price == r.price && qty <= r.qty) {
            r.qty = qty;
            return {OrderStatus::Resting, 0, qty, RejectReason::None};
        }
        const Side side = r.side;
        cancel(id);
        return submit({id, side, OrderType::Limit, TimeInForce::GTC, price, qty}, trades);
    }

    // Hloubka od nejlepší ceny (bidy sestupně, asky vzestupně).
    std::vector<LevelInfo> depth(Side side) const {
        std::map<Price, LevelInfo> levels;
        for (const Resting& r : orders_) {
            if (r.side != side) continue;
            LevelInfo& l = levels[r.price];
            l.price = r.price;
            l.qty += r.qty;
            ++l.orders;
        }
        std::vector<LevelInfo> out;
        for (const auto& [price, info] : levels) out.push_back(info);
        if (side == Side::Buy) std::reverse(out.begin(), out.end());
        return out;
    }

    // Příkazy na hladině v pořadí priority (podle pořadového čísla).
    std::vector<OrderInfo> orders_at(Side side, Price price) const {
        std::vector<Resting> level;
        for (const Resting& r : orders_) {
            if (r.side == side && r.price == price) level.push_back(r);
        }
        std::sort(level.begin(), level.end(),
                  [](const Resting& a, const Resting& b) { return a.seq < b.seq; });
        std::vector<OrderInfo> out;
        for (const Resting& r : level) out.push_back({r.id, r.side, r.price, r.qty});
        return out;
    }

    std::size_t order_count() const { return orders_.size(); }

private:
    struct Resting {
        OrderId id;
        Side side;
        Price price;
        Quantity qty;
        std::uint64_t seq;
    };

    std::optional<std::size_t> index_of(OrderId id) const {
        for (std::size_t i = 0; i < orders_.size(); ++i) {
            if (orders_[i].id == id) return i;
        }
        return std::nullopt;
    }

    std::vector<Resting> orders_;
    std::uint64_t next_seq_ = 0;
};

}  // namespace ob::ref
