# QFlow

QFlow is an independent open-source quantitative / low-latency trading system
built from scratch in **C++** (hot path) with a **Python** research layer (cold path).

```text
market data → event engine → strategy → matcher/portfolio → (optional) Python research
```

## Build

On Linux, install CMake 3.20+, a C++17 compiler, Boost.System, OpenSSL,
and nlohmann/json development packages. For example on Debian/Ubuntu:

```bash
sudo apt install cmake g++ libboost-system-dev libssl-dev nlohmann-json3-dev
```

Python bindings are optional. Enabling them requires Python 3 development
headers and downloads pybind11 on the first configure.

```bash
bash build.sh                 # core + crypto recorder/replay + ctest
bash build.sh --run           # also run ./build/qflow_cli
QFLOW_BUILD_PYTHON=ON bash build.sh  # also build Python bindings
```

## Crypto market data (read only)

The Binance Spot recorder uses Boost.Beast, OpenSSL and nlohmann/json.
It records public trades and depth updates with local receive timestamps in
JSONL, along with REST depth snapshots. No API key or order submission is used.

```bash
bash build.sh
./build/qflow_crypto_record BTCUSDT data/btcusdt.jsonl
./build/qflow_crypto_replay data/btcusdt.jsonl
```

Stop recording with Ctrl-C. The replay checks depth update continuity and
reports gaps. A failed connection exits with an error; restart the recorder
to reconnect. Snapshot and diff quantities remain decimal strings until
symbol filters are integrated. This is an ingestion prototype, not a trading
gateway or an accurate execution simulator.

## Layout

| Path | Purpose |
|------|---------|
| `cpp/include/qflow/` | Public C++ headers |
| `cpp/src/` | Core implementation |
| `cpp/tests/` | C++ unit tests (ctest) |
| `cpp/python/` | pybind11 module sources |
| `python/examples/` | Python smoke scripts |
| `data/` | Sample CSV ticks |

## Core modules

| Module | Headers / notes |
|--------|-----------------|
| Market data | `tick.hpp`, `bar.hpp`, `top_of_book.hpp`, `layout.hpp` |
| Engine / feed | `engine.hpp`, `feed.hpp` |
| Account | `order.hpp`, `portfolio.hpp` |
| Strategy / backtest | `strategy.hpp`, `backtest.hpp` |
| Indicators | `indicator.hpp` |
| Concurrency | `spsc_queue.hpp` |
| Wire protocol | `protocol.hpp` (`T,ts,id,px,size,side`) |
| Risk / gateway | `risk.hpp`, `gateway.hpp` (sim vs paper/live boundary) |
| Python | import `qflow` after build (`PYTHONPATH=build`) |

Lesson notes and personal study plans are gitignored and not part of the public tree.

## License

TBD (will be set before the first public release).
