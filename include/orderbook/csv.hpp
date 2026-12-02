#pragma once

#include <cstddef>
#include <iosfwd>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "orderbook/order_book.hpp"
#include "orderbook/types.hpp"

namespace ob::csv {

// Formát vstupu (jeden příkaz na řádek, prázdné řádky a řádky s '#' se přeskočí,
// hlavička začínající "action" také):
//
//   NEW,<id>,<BUY|SELL>,<LIMIT|MARKET>,<cena>,<množství>[,<GTC|IOC|FOK>]
//   CANCEL,<id>
//   MODIFY,<id>,<nová cena>,<nové množství>
//
// Cena je desetinné číslo s nejvýš dvěma místy ("100", "100.5", "100.25").
// U MARKET se cena nechává prázdná. Výchozí TIF je GTC (u MARKET IOC).

enum class CommandKind { New, Cancel, Modify };

struct Command {
    CommandKind kind = CommandKind::New;
    NewOrder order;  // u CANCEL je platné jen id, u MODIFY id, price a qty
};

class ParseError : public std::runtime_error {
public:
    ParseError(std::size_t line, const std::string& message);
    [[nodiscard]] std::size_t line() const noexcept { return line_; }

private:
    std::size_t line_;
};

// "100.25" -> 10025 tick. Vrací nullopt pro neplatný nebo nekladný zápis.
std::optional<Price> parse_price(std::string_view text);
std::string format_price(Price price);

// Rozparsuje jeden neprázdný řádek. Při chybě vyhodí std::invalid_argument.
Command parse_command(std::string_view line);

struct ReplayStats {
    std::size_t commands = 0;
    std::size_t trades = 0;
    std::size_t rejected = 0;
    std::size_t killed = 0;
    Quantity volume = 0;
};

// Přehraje příkazy z `in` do knihy a obchody zapíše jako CSV do `trades_out`:
//   trade_id,taker_id,maker_id,aggressor,price,qty
// Když je `events` nenulové, zapisuje do něj i odmítnuté a zrušené příkazy.
// Chybný řádek vyhodí ParseError s číslem řádku.
ReplayStats replay(std::istream& in, OrderBook& book, std::ostream& trades_out,
                   std::ostream* events = nullptr);

}  // namespace ob::csv
