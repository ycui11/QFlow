#include "qflow/equities.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <nlohmann/json.hpp>
#include "qflow/gateway.hpp"

namespace qflow {
namespace {
using Json = nlohmann::json;

TimestampNs parse_utc(const std::string& text) {
  std::tm utc{};
  const char* cursor = strptime(text.c_str(), "%Y-%m-%dT%H:%M:%S", &utc);
  if (!cursor || cursor != text.data() + 19) throw std::invalid_argument("invalid UTC time");
  TimestampNs fraction = 0;
  if (*cursor == '.') {
    ++cursor;
    if (*cursor < '0' || *cursor > '9') throw std::invalid_argument("empty fraction");
    for (int scale = 100000000; scale && *cursor >= '0' && *cursor <= '9'; scale /= 10) {
      fraction += (*cursor++ - '0') * scale;
    }
  }
  const auto seconds = timegm(&utc);
  char canonical[32];
  std::strftime(canonical, sizeof canonical, "%Y-%m-%dT%H:%M:%S", &utc);
  if (cursor != text.data() + text.size() - 1 || *cursor != 'Z' ||
      text.compare(0, 19, canonical) != 0 || seconds < 0 ||
      seconds > (std::numeric_limits<TimestampNs>::max() - fraction) / 1000000000) {
    throw std::invalid_argument("invalid UTC timestamp");
  }
  return seconds * 1000000000 + fraction;
}

Quantity size_field(const Json& value) {
  if (!value.is_number_integer() || value < 0 ||
      value > std::numeric_limits<Quantity>::max()) throw std::invalid_argument("invalid size");
  return value.get<Quantity>();
}
}  // namespace

EquityBatch normalize_equities(const Json& messages, TimestampNs received) {
  if (!messages.is_array() || messages.empty() || received <= 0)
    throw std::invalid_argument("invalid equities batch or receive time");
  EquityBatch result;
  for (const auto& message : messages) {
    EquityEvent event{message.at("S").get<std::string>(),
                      parse_utc(message.at("t").get<std::string>()), received, {}};
    if (event.symbol.empty()) throw std::invalid_argument("empty symbol");
    const auto& type = message.at("T");
    if (type == "t") {
      Trade trade{message.at("p").get<double>(), size_field(message.at("s"))};
      if (!(trade.price > 0) || !trade.size) throw std::invalid_argument("invalid trade");
      event.data = trade;
    } else if (type == "q") {
      Quote quote{message.at("bp").get<double>(), message.at("ap").get<double>(),
                  size_field(message.at("bs")), size_field(message.at("as"))};
      if (quote.bid < 0 || quote.ask < 0) throw std::invalid_argument("negative quote");
      event.data = quote;
    } else {
      throw std::invalid_argument("expected trade or quote");
    }
    result.push_back(std::move(event));
  }
  return result;
}

void EquityState::update(const EquityEvent& event) {
  if (auto trade = std::get_if<Trade>(&event.data)) {
    last = *trade;
    ++trades;
  } else {
    book = std::get<Quote>(event.data);
    ++quotes;
  }
  const auto delay = event.received_ns - event.exchange_ns;
  const auto count = trades + quotes;
  if (delay < 0) ++negative;
  minimum = count == 1 ? delay : std::min(minimum, delay);
  maximum = count == 1 ? delay : std::max(maximum, delay);
  mean += (delay - mean) / count;
}

EquityPipeline::EquityPipeline(std::ostream& output, std::optional<SimRequest> request, bool live)
    : output_(output), request_(std::move(request)), live_(live), worker_([this] {
        try {
          consume();
        } catch (...) {
          error_ = std::current_exception();
          failed_ = true;
        }
      }) {}

EquityPipeline::~EquityPipeline() {
  closing_ = true;
  if (worker_.joinable()) worker_.join();
}

void EquityPipeline::publish(EquityBatch batch) {
  do {
    if (failed_) std::rethrow_exception(error_);
    if (closing_) throw std::logic_error("pipeline closed");
    if (queue_.try_push(std::move(batch))) return;
    std::this_thread::yield();
  } while (true);
}

void EquityPipeline::consume() {
  auto next_report = std::chrono::steady_clock::now();
  EquityBatch batch;
  while (!closing_ || !queue_.empty()) {
    if (!queue_.try_pop(batch)) {
      std::this_thread::sleep_for(std::chrono::microseconds(50));
      continue;
    }
    for (const auto& event : batch) {
      auto& state = states_[event.symbol];
      state.update(event);
      if (request_ && event.symbol == request_->symbol &&
          std::holds_alternative<Quote>(event.data) && state.book->valid()) {
        simulate(*state.book, event.received_ns);
        request_.reset();
      }
    }
    if (live_ && std::chrono::steady_clock::now() >= next_report) {
      print_states();
      next_report = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    }
  }
}

void EquityPipeline::finish() {
  closing_ = true;
  if (worker_.joinable()) worker_.join();
  if (error_) std::rethrow_exception(error_);
}

void EquityPipeline::report() const {
  if (worker_.joinable()) throw std::logic_error("finish before reporting");
  if (request_) output_ << "SIM REJECTED no valid quote for " << request_->symbol << '\n';
  print_states();
}

void EquityPipeline::print_states() const {
  for (const auto& [symbol, state] : states_) {
    output_ << "symbol=" << symbol << " trades=" << state.trades << " quotes=" << state.quotes;
    if (state.last) output_ << " last=" << state.last->price << " size=" << state.last->size;
    if (state.book) {
      const auto& q = *state.book;
      output_ << " bid=" << q.bid << " bid_size=" << q.bid_size
              << " ask=" << q.ask << " ask_size=" << q.ask_size;
      if (q.valid()) output_ << " mid=" << (q.bid + q.ask) / 2 << " spread=" << q.ask - q.bid;
      else output_ << " invalid_book";
    }
    output_ << " latency_ms[min/mean/max]=" << state.minimum / 1e6 << '/'
            << state.mean / 1e6 << '/' << state.maximum / 1e6
            << " negative=" << state.negative << '\n';
  }
}

// One local IOC against the first valid quote, never a network order.
void EquityPipeline::simulate(const Quote& quote, TimestampNs received) {
  constexpr double tick = 0.0001;
  constexpr MoneyCents cash = 10000000;
  Portfolio portfolio(cash);
  RiskLimits limits;
  limits.max_order_qty = 1000;
  limits.max_order_notional_cents = cash;
  RiskGate risk(limits);
  SimOrderGateway gateway(portfolio, risk, tick);
  const bool buy = request_->side == Side::Buy;
  const double price = buy ? quote.ask : quote.bid;
  if (price > cash / 100.0) {
    output_ << "SIM REJECTED price exceeds simulation budget\n";
    return;
  }
  Order order;
  order.instrument_id = 1;
  order.side = request_->side;
  order.quantity = request_->quantity;
  order.limit_price = std::llround(price / tick);
  order.created_ts_ns = received;
  std::string reason;
  const auto id = gateway.submit(order, &reason);
  if (!id) {
    output_ << "SIM REJECTED " << reason << '\n';
    return;
  }
  output_ << "SIM ACCEPTED id=" << id << " symbol=" << request_->symbol
          << " side=" << (buy ? "BUY" : "SELL") << " qty=" << order.quantity << '\n';
  const auto quantity = std::min(order.quantity, buy ? quote.ask_size : quote.bid_size);
  Fill fill{id, 1, received, order.side, order.limit_price, quantity};
  if (!portfolio.apply_fill(fill, tick, &reason)) throw std::runtime_error(reason);
  auto* working = portfolio.find_order(id);
  output_ << (is_open(*working) ? "SIM PARTIALLY_FILLED" : "SIM FILLED")
          << " id=" << id << " qty=" << quantity << " price=" << fill.price * tick
          << " position=" << portfolio.position(1).quantity
          << " cash_cents=" << portfolio.cash_cents() << '\n';
  if (is_open(*working)) {
    working->status = OrderStatus::Cancelled;
    output_ << "SIM CANCELLED id=" << id << " remaining=" << leaves(*working) << '\n';
  }
}
}  // namespace qflow
