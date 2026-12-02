#include "orderbook/csv.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <istream>
#include <limits>
#include <ostream>
#include <vector>

namespace ob::csv {

ParseError::ParseError(std::size_t line, const std::string& message)
    : std::runtime_error("řádek " + std::to_string(line) + ": " + message), line_(line) {}

namespace {

std::string_view trim(std::string_view s) {
    const auto is_space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}

std::vector<std::string_view> split(std::string_view line) {
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t comma = line.find(',', start);
        if (comma == std::string_view::npos) {
            fields.push_back(trim(line.substr(start)));
            return fields;
        }
        fields.push_back(trim(line.substr(start, comma - start)));
        start = comma + 1;
    }
}

bool iequals(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::toupper(static_cast<unsigned char>(x)) ==
               std::toupper(static_cast<unsigned char>(y));
    });
}

template <class Int>
std::optional<Int> parse_int(std::string_view text) {
    Int value{};
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(first, last, value);
    if (ec != std::errc{} || ptr != last || text.empty()) return std::nullopt;
    return value;
}

[[noreturn]] void bad(const std::string& message) {
    throw std::invalid_argument(message);
}

OrderId parse_id(std::string_view text) {
    const auto id = parse_int<OrderId>(text);
    if (!id) bad("neplatné id '" + std::string(text) + "'");
    return *id;
}

Quantity parse_qty(std::string_view text, bool allow_zero) {
    const auto qty = parse_int<Quantity>(text);
    if (!qty || *qty < 0 || (*qty == 0 && !allow_zero)) {
        bad("neplatné množství '" + std::string(text) + "'");
    }
    return *qty;
}

Price parse_price_field(std::string_view text) {
    const auto price = parse_price(text);
    if (!price) bad("neplatná cena '" + std::string(text) + "'");
    return *price;
}

void expect_fields(const std::vector<std::string_view>& f, std::size_t min, std::size_t max) {
    if (f.size() < min || f.size() > max) {
        bad("příkaz " + std::string(f[0]) + " čeká " + std::to_string(min) +
            (min == max ? "" : "-" + std::to_string(max)) + " polí, má " +
            std::to_string(f.size()));
    }
}

}  // namespace

std::optional<Price> parse_price(std::string_view text) {
    const std::size_t dot = text.find('.');
    const std::string_view whole = text.substr(0, dot);
    std::string_view frac =
        dot == std::string_view::npos ? std::string_view{} : text.substr(dot + 1);
    if (whole.empty() || frac.size() > 2) return std::nullopt;
    if (dot != std::string_view::npos && frac.empty()) return std::nullopt;  // "100."
    if (!std::all_of(whole.begin(), whole.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    if (!std::all_of(frac.begin(), frac.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }

    const auto units = parse_int<Price>(whole);
    if (!units || *units > std::numeric_limits<Price>::max() / 100 - 1) return std::nullopt;
    Price cents = 0;
    if (!frac.empty()) {
        cents = *parse_int<Price>(frac);
        if (frac.size() == 1) cents *= 10;
    }
    const Price ticks = *units * 100 + cents;
    if (ticks <= 0) return std::nullopt;
    return ticks;
}

std::string format_price(Price price) {
    const Price units = price / 100;
    const Price cents = price % 100;
    return std::to_string(units) + (cents < 10 ? ".0" : ".") + std::to_string(cents);
}

Command parse_command(std::string_view line) {
    const auto f = split(line);
    const std::string_view action = f[0];
    Command cmd;

    if (iequals(action, "NEW")) {
        expect_fields(f, 6, 7);
        cmd.kind = CommandKind::New;
        cmd.order.id = parse_id(f[1]);

        if (iequals(f[2], "BUY")) {
            cmd.order.side = Side::Buy;
        } else if (iequals(f[2], "SELL")) {
            cmd.order.side = Side::Sell;
        } else {
            bad("neznámá strana '" + std::string(f[2]) + "'");
        }

        if (iequals(f[3], "LIMIT")) {
            cmd.order.type = OrderType::Limit;
            cmd.order.price = parse_price_field(f[4]);
            cmd.order.tif = TimeInForce::GTC;
        } else if (iequals(f[3], "MARKET")) {
            cmd.order.type = OrderType::Market;
            if (!f[4].empty()) bad("MARKET příkaz nemá mít cenu");
            cmd.order.tif = TimeInForce::IOC;
        } else {
            bad("neznámý typ '" + std::string(f[3]) + "'");
        }

        cmd.order.qty = parse_qty(f[5], false);

        if (f.size() == 7 && !f[6].empty()) {
            if (iequals(f[6], "GTC")) {
                if (cmd.order.type == OrderType::Market) bad("MARKET příkaz nemůže být GTC");
                cmd.order.tif = TimeInForce::GTC;
            } else if (iequals(f[6], "IOC")) {
                cmd.order.tif = TimeInForce::IOC;
            } else if (iequals(f[6], "FOK")) {
                cmd.order.tif = TimeInForce::FOK;
            } else {
                bad("neznámé TIF '" + std::string(f[6]) + "'");
            }
        }
    } else if (iequals(action, "CANCEL")) {
        expect_fields(f, 2, 2);
        cmd.kind = CommandKind::Cancel;
        cmd.order.id = parse_id(f[1]);
    } else if (iequals(action, "MODIFY")) {
        expect_fields(f, 4, 4);
        cmd.kind = CommandKind::Modify;
        cmd.order.id = parse_id(f[1]);
        cmd.order.price = parse_price_field(f[2]);
        cmd.order.qty = parse_qty(f[3], true);
    } else {
        bad("neznámá akce '" + std::string(action) + "'");
    }
    return cmd;
}

ReplayStats replay(std::istream& in, OrderBook& book, std::ostream& trades_out,
                   std::ostream* events) {
    ReplayStats stats;
    std::vector<Trade> trades;
    std::string raw;
    std::size_t line_no = 0;

    trades_out << "trade_id,taker_id,maker_id,aggressor,price,qty\n";

    auto event = [&](std::string_view what, const Command& cmd, const ExecReport& r) {
        if (events == nullptr) return;
        *events << "line " << line_no << ": " << what << ' ' << cmd.order.id << ' '
                << to_string(r.status);
        if (r.status == OrderStatus::Rejected) *events << ' ' << to_string(r.reason);
        if (r.status == OrderStatus::Cancelled) *events << " filled=" << r.filled;
        *events << '\n';
    };

    while (std::getline(in, raw)) {
        ++line_no;
        const std::string_view line = trim(raw);
        if (line.empty() || line.front() == '#') continue;
        if (stats.commands == 0 && line.size() >= 6 && iequals(line.substr(0, 6), "action"))
            continue;

        Command cmd;
        try {
            cmd = parse_command(line);
        } catch (const std::invalid_argument& e) {
            throw ParseError(line_no, e.what());
        }
        ++stats.commands;

        trades.clear();
        ExecReport report;
        switch (cmd.kind) {
            case CommandKind::New:
                report = book.submit(cmd.order, trades);
                if (report.status == OrderStatus::Rejected ||
                    report.status == OrderStatus::Killed ||
                    report.status == OrderStatus::Cancelled) {
                    event("NEW", cmd, report);
                }
                break;
            case CommandKind::Cancel:
                if (book.cancel(cmd.order.id)) {
                    report = {OrderStatus::Cancelled, 0, 0, RejectReason::None};
                } else {
                    report = {OrderStatus::Rejected, 0, 0, RejectReason::UnknownOrder};
                    event("CANCEL", cmd, report);
                }
                break;
            case CommandKind::Modify:
                report = book.modify(cmd.order.id, cmd.order.price, cmd.order.qty, trades);
                if (report.status == OrderStatus::Rejected) event("MODIFY", cmd, report);
                break;
        }
        if (report.status == OrderStatus::Rejected) ++stats.rejected;
        if (report.status == OrderStatus::Killed) ++stats.killed;

        for (const Trade& t : trades) {
            ++stats.trades;
            stats.volume += t.qty;
            trades_out << stats.trades << ',' << t.taker << ',' << t.maker << ','
                       << to_string(t.taker_side) << ',' << format_price(t.price) << ',' << t.qty
                       << '\n';
        }
    }
    return stats;
}

}  // namespace ob::csv
