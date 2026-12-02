#pragma once

#include <cstdint>
#include <string_view>

namespace ob {

using OrderId = std::uint64_t;
using Price = std::int64_t;     // cena v tickách (1 tick = 0.01)
using Quantity = std::int64_t;  // počet kusů

enum class Side : std::uint8_t { Buy, Sell };
enum class OrderType : std::uint8_t { Limit, Market };

// GTC = zbytek zůstane v knize, IOC = zbytek se zruší, FOK = celé hned, nebo nic.
enum class TimeInForce : std::uint8_t { GTC, IOC, FOK };

struct NewOrder {
    OrderId id = 0;
    Side side = Side::Buy;
    OrderType type = OrderType::Limit;
    TimeInForce tif = TimeInForce::GTC;
    Price price = 0;  // u market příkazu se ignoruje
    Quantity qty = 0;
};

struct Trade {
    OrderId taker = 0;  // příchozí (agresivní) příkaz
    OrderId maker = 0;  // příkaz, který ležel v knize
    Side taker_side = Side::Buy;
    Price price = 0;  // vždy cena makera
    Quantity qty = 0;

    bool operator==(const Trade&) const = default;
};

enum class OrderStatus : std::uint8_t {
    Resting,    // (zbytek) leží v knize; filled může být > 0
    Filled,     // vyplněno celé
    Cancelled,  // zbytek zrušen (IOC, market, modify na 0)
    Killed,     // FOK nešel vyplnit celý, nic se neobchodovalo
    Rejected,   // neplatný požadavek, kniha beze změny
};

enum class RejectReason : std::uint8_t {
    None,
    DuplicateId,
    InvalidQuantity,
    InvalidPrice,
    UnknownOrder,
};

struct ExecReport {
    OrderStatus status = OrderStatus::Rejected;
    Quantity filled = 0;   // kolik se zobchodovalo touto operací
    Quantity resting = 0;  // kolik po operaci leží v knize
    RejectReason reason = RejectReason::None;

    bool operator==(const ExecReport&) const = default;
};

struct LevelInfo {
    Price price = 0;
    Quantity qty = 0;
    std::uint32_t orders = 0;

    bool operator==(const LevelInfo&) const = default;
};

struct OrderInfo {
    OrderId id = 0;
    Side side = Side::Buy;
    Price price = 0;
    Quantity qty = 0;

    bool operator==(const OrderInfo&) const = default;
};

constexpr Side opposite(Side s) noexcept {
    return s == Side::Buy ? Side::Sell : Side::Buy;
}

std::string_view to_string(Side s) noexcept;
std::string_view to_string(OrderStatus s) noexcept;
std::string_view to_string(RejectReason r) noexcept;

}  // namespace ob
