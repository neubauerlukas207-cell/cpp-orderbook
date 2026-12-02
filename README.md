# cpp-orderbook

[![CI](https://github.com/neubauerlukas207-cell/cpp-orderbook/actions/workflows/ci.yml/badge.svg)](https://github.com/neubauerlukas207-cell/cpp-orderbook/actions/workflows/ci.yml)

Párovací engine burzy (**limit order book**) v C++20 bez běhových závislostí. Umí limit a market příkazy, **IOC/FOK**, cancel a modify s **cenově-časovou prioritou**, cancel v **O(1)** a zvládne **miliony operací za sekundu**. Správnost hlídá property test proti naivní referenční implementaci.

```
$ ob_replay --events examples/session.csv
trade_id,taker_id,maker_id,aggressor,price,qty
1,7,1,BUY,101.00,50
2,7,3,BUY,101.00,30
3,7,2,BUY,101.50,20
4,8,4,SELL,100.00,60
5,8,6,SELL,100.00,20
6,8,5,SELL,99.50,10
line 14: NEW 9 KILLED
line 16: NEW 10 CANCELLED filled=20
7,10,2,BUY,101.50,20
8,13,5,SELL,99.50,15
line 25: CANCEL 12 REJECTED UNKNOWN_ORDER
line 27: NEW 5 REJECTED DUPLICATE_ID
příkazů: 18, obchodů: 8, objem: 225, odmítnuto: 2, FOK zabito: 1, v knize: 2
        BID (qty/příkazů) |          ASK (qty/příkazů)
             55/1 @ 99.50 |
             25/1 @ 99.00 |
```

Obchody jdou jako CSV na stdout, události a souhrn na stderr (tady proložené). Vstup [`examples/session.csv`](examples/session.csv) je okomentovaný – ukazuje časovou prioritu, market příkaz přes víc hladin, zabitý FOK, IOC, modify a odmítnutí.

## Jak to funguje

```
             bids_ (std::map<Price, Level*>)          asks_ (std::map<Price, Level*>)
                 ...                                       101.50 ─► [2]⇄[9]
   nejlepší ─►  100.00 ─► [4]⇄[6]⇄[11]        nejlepší ─► 101.00 ─► [1]⇄[3]
                 99.50 ─► [5]                              ...
                            ▲
   IdMap: id ──────────────┘  (otevřená adresace, id → Order*)
```

- **Cenová hladina** (`Level`) drží příkazy v **intruzivním obousměrném seznamu** – ukazatele `prev`/`next` jsou přímo v příkazu, takže FIFO fronta nic nealokuje. Hladina si pamatuje součet množství a počet příkazů (hloubka knihy je zadarmo) a **vlastní iterátor do `std::map`**.
- **Cancel je O(1):** najít příkaz v hash mapě → vyvázat ze seznamu → když hladina zůstala prázdná, smazat ji přes uložený iterátor (amortizovaně O(1), bez hledání v mapě).
- **Párování:** příchozí příkaz bere protistranu od nejlepší ceny, na hladině od nejstaršího příkazu. Obchod je vždy za cenu makera. Částečně vyplněný maker si prioritu nechává.
- **IdMap** (`include/orderbook/id_map.hpp`) je vlastní hash mapa s lineárním zkoušením a mazáním zpětným posunem (bez „náhrobků“), Fibonacciho hashování. Proti `std::unordered_map` nealokuje na prvek.
- **Pooly objektů** recyklují příkazy i hladiny přes free-list, takže v ustáleném provozu engine nevolá alokátor.

### Pravidla

| Příkaz | Chování |
|---|---|
| `LIMIT GTC` | spáruje, co jde do limitní ceny, zbytek leží v knize |
| `LIMIT IOC` | spáruje, co jde, zbytek zruší |
| `LIMIT FOK` | nejdřív spočítá dostupnou likviditu do limitu; když nestačí, nic se nestane (`KILLED`) |
| `MARKET` | bere za jakoukoli cenu, nikdy neleží v knize (IOC nebo FOK) |
| `CANCEL` | odstraní ležící příkaz; neznámé id = odmítnutí |
| `MODIFY` | snížení množství při stejné ceně **zachová prioritu**; změna ceny nebo zvýšení množství = nový příkaz na konci fronty (a při křížení hned obchoduje); množství 0 = cancel |

Odmítá se nekladné množství, nekladná limitní cena a duplicitní id živého příkazu. Id vyplněného nebo zrušeného příkazu lze znovu použít.

| Soubor | Co dělá |
|---|---|
| `include/orderbook/order_book.hpp`, `src/order_book.cpp` | kniha, párování, cancel/modify, kontrola invariantů |
| `include/orderbook/id_map.hpp` | hash mapa id → příkaz |
| `include/orderbook/object_pool.hpp` | pool se stabilními adresami a free-listem |
| `include/orderbook/csv.hpp`, `src/csv.cpp` | parser příkazů, ceny v pevné řádové čárce, replay |
| `tools/replay_main.cpp` | CLI `ob_replay` |
| `bench/bench_main.cpp` | benchmark `ob_bench` |

### Formát vstupu

```
NEW,<id>,<BUY|SELL>,<LIMIT|MARKET>,<cena>,<množství>[,<GTC|IOC|FOK>]
CANCEL,<id>
MODIFY,<id>,<nová cena>,<nové množství>
```

Cena má nejvýš dvě desetinná místa a uvnitř se drží jako celé číslo v tickách (0.01) – žádná čísla s plovoucí čárkou. Prázdné řádky, komentáře `#` a hlavička se přeskočí, chybný řádek skončí chybou s jeho číslem.

## Výkon

`ob_bench 2000000` – toky příkazů se vygenerují předem, měří se jen kniha. Čísla z CI (GitHub runner s AMD EPYC, GCC 14, `-O3`), každý běh je přidává do souhrnu:

| scénář | operací | Mops/s | ns/op |
|---|---:|---:|---:|
| vložení limit příkazu (bez obchodu) | 2 000 000 | **7,0** | 143 |
| cancel v náhodném pořadí | 2 000 000 | **7,1** | 140 |
| smíšený tok s obchody | 2 000 000 | **9,5** | 105 |

Latence jedné operace ve smíšeném toku (včetně měření času): p50 171 ns, p99 560 ns, p99.9 881 ns.

Smíšený tok: 50 % pasivních limitů kolem středu, 25 % cancelů, 10 % modify, 15 % agresivních příkazů (IOC, market, FOK). Cancel v náhodném pořadí nad 2 miliony ležících příkazů je nejpomalejší, protože každý skok do paměti je mimo cache.

## Testy

**91 testů** (GoogleTest), v CI pod GCC 14 i Clang 18, v Release i s **AddressSanitizerem a UndefinedBehaviorSanitizerem**:

- **Property test proti referenční implementaci** – `tests/reference_book.hpp` je záměrně naivní kniha (vektor příkazů, lineární hledání nejlepší ceny a nejstaršího příkazu). Náhodné toky (4 profily × 8 semínek × 4 000 operací: úzký spread s hodně obchody, hluboká kniha, hodně cancelů/modify, agresivní příkazy, neplatné a duplicitní požadavky) jdou do obou knih a po každé operaci se musí shodovat výsledek i obchody; průběžně se porovná celá hloubka a pořadí příkazů na každé hladině. Po každém kroku se navíc ověřují invarianty (součty hladin, odkazy seznamu, nepřekřížená kniha, žádný únik z poolů).
- **Scénáře** – časová a cenová priorita, cena makera, částečná plnění, průchod víc hladinami, market na prázdné knize, IOC, FOK (přesně dost / málo / likvidita za limitem), cancel hlavy/středu/konce fronty, modify se zachováním i ztrátou priority, přecenění přes spread, validace.
- **CSV** – parsování cen (`100.255`, `1e3`, `-1`, přetečení…), chybné řádky, čísla řádků v chybách, celý replay.
- **IdMap** – 200 000 náhodných vložení a mazání na malém prostoru klíčů (dlouhé řetězce kolizí) porovnaných s `std::unordered_map`.
- **Smoke test v CI** – replay ukázkové session se porovná s [`examples/session.expected.csv`](examples/session.expected.csv), čtení ze stdin, návratový kód při chybě.

Že testy opravdu něco hlídají, jsem ověřil zanesenými chybami: zvýšení množství přes modify bez ztráty priority, `<` místo `<=` při křížení cen, LIFO místo FIFO na hladině, IOC, který zůstane ležet, a nesnížený součet hladiny – každou zachytilo 14 až 44 testů.

## Spuštění

Potřeba je CMake ≥ 3.25 a kompilátor s C++20 (GCC 12+, Clang 16+, MSVC 2022). GoogleTest se stáhne sám přes `FetchContent`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

./build/ob_replay --events examples/session.csv     # replay, obchody na stdout
./build/ob_replay - < prikazy.csv > obchody.csv     # ze stdin
./build/ob_bench 2000000                            # benchmark

# se sanitizery (GCC/Clang)
cmake -S . -B build-asan -DOB_SANITIZE=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
```

Formátování hlídá `clang-format` 18 (`.clang-format`).

## Omezení a další kroky

Engine je jednovláknový a drží jeden instrument. Chybí prevence obchodu sama se sebou (self-trade prevention), skryté a iceberg příkazy, stop příkazy a denní platnost (DAY/GTD). Další kroky: hladiny v poli indexovaném cenou místo `std::map` pro úzké cenové pásmo, binární protokol místo CSV a vstup přes lock-free frontu z jiného vlákna.
