#include "qflow/equities.hpp"

#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>

namespace {
void check(bool condition) {
  if (!condition) throw std::runtime_error("equities check failed");
}
}

int main() {
  auto messages = nlohmann::json::parse(R"([
    {"S":"A","T":"q","bp":10,"ap":11,"bs":4,"as":5,"t":"1970-01-01T00:00:01.000000001Z"},
    {"S":"A","T":"t","p":10.5,"s":2,"t":"1970-01-01T00:00:01.1Z"}
  ])");
  const auto batch = qflow::normalize_equities(messages, 1000000002);
  qflow::EquityState state;
  for (const auto& event : batch) state.update(event);
  check(state.book->bid == 10 && state.last->price == 10.5);
  check(state.maximum == 1 && state.minimum == -99999998 && state.negative == 1);
  messages[0]["as"] = 0;
  state.update(qflow::normalize_equities(messages, 1000000002).front());
  check(!state.book->valid());
  messages[0]["t"] = "2026-02-30T12:00:00Z";
  try {
    qflow::normalize_equities(messages, 1);
    return 1;
  } catch (const std::invalid_argument&) {}

  auto run = [&](qflow::Side side, qflow::Quantity quantity) {
    std::ostringstream output;
    qflow::EquityPipeline pipeline(output, qflow::SimRequest{"A", side, quantity});
    for (int i = 0; i < 3000; ++i) pipeline.publish(batch);
    pipeline.finish();
    pipeline.report();
    const auto result = output.str();
    check(result.find("trades=3000 quotes=3000") != std::string::npos);
    return result;
  };
  const auto buy = run(qflow::Side::Buy, 8);
  check(buy.find("PARTIALLY_FILLED id=1 qty=5 price=11 position=5") != std::string::npos);
  check(buy.find("CANCELLED id=1 remaining=3") != std::string::npos);
  check(run(qflow::Side::Sell, 2).find("FILLED id=1 qty=2 price=10 position=-2") != std::string::npos);
  check(run(qflow::Side::Buy, 1001).find("REJECTED") != std::string::npos);
}
