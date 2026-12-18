#pragma once

#include <atomic>
#include <exception>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include <nlohmann/json_fwd.hpp>
#include "qflow/spsc_queue.hpp"
#include "qflow/types.hpp"

namespace qflow {
struct Trade {
  double price;
  Quantity size;
};

struct Quote {
  double bid, ask;
  Quantity bid_size, ask_size;
  bool valid() const {
    return bid > 0 && ask >= bid && bid_size > 0 && ask_size > 0;
  }
};

struct EquityEvent {
  std::string symbol;
  TimestampNs exchange_ns, received_ns;
  std::variant<Trade, Quote> data;
};

using EquityBatch = std::vector<EquityEvent>;
EquityBatch normalize_equities(const nlohmann::json& messages, TimestampNs received);

struct EquityState {
  std::size_t trades = 0, quotes = 0, negative = 0;
  std::optional<Trade> last;
  std::optional<Quote> book;
  TimestampNs minimum = 0, maximum = 0;
  long double mean = 0;
  void update(const EquityEvent& event);
};

struct SimRequest {
  std::string symbol;
  Side side;
  Quantity quantity;
};

// A single producer feeds the worker. Only inspect results after finish().
class EquityPipeline {
 public:
  explicit EquityPipeline(std::ostream& output, std::optional<SimRequest> request = {},
                          bool live = false);
  ~EquityPipeline();
  void publish(EquityBatch batch);
  void finish();
  void report() const;

 private:
  void consume();
  void print_states() const;
  void simulate(const Quote& quote, TimestampNs received);
  std::ostream& output_;
  std::optional<SimRequest> request_;
  std::map<std::string, EquityState> states_;
  SpscQueue<EquityBatch, 1024> queue_;
  std::atomic<bool> closing_{false}, failed_{false};
  std::exception_ptr error_;
  bool live_;
  std::thread worker_;
};
}  // namespace qflow
