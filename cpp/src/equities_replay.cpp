#include <cstddef>
#include <fstream>
#include <iostream>
#include <charconv>
#include "qflow/equities.hpp"
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

int main(int argc, char** argv) {
  if (argc != 2 && argc != 6) {
    std::cerr << "usage: qflow_equities_replay recording.jsonl [--simulate SYMBOL BUY|SELL QTY]\n";
    return 2;
  }
  std::ifstream input(argv[1]);
  if (!input) {
    std::cerr << "cannot open equities recording\n";
    return 1;
  }

  std::optional<qflow::SimRequest> request;
  if (argc == 6) {
    const std::string side = argv[4], quantity = argv[5];
    qflow::Quantity size = 0;
    const auto end = quantity.data() + quantity.size();
    const auto parsed = std::from_chars(quantity.data(), end, size);
    if (std::string(argv[2]) != "--simulate" || !*argv[3] ||
        (side != "BUY" && side != "SELL") || parsed.ec != std::errc{} ||
        parsed.ptr != end || size <= 0) {
      std::cerr << "expected --simulate SYMBOL BUY|SELL positive_quantity\n";
      return 2;
    }
    request = qflow::SimRequest{argv[3], side == "BUY" ? qflow::Side::Buy : qflow::Side::Sell, size};
  }
  std::size_t line_number = 0;
  std::size_t batches = 0;
  try {
    qflow::EquityPipeline pipeline(std::cout, request);
    std::string line;
    while (std::getline(input, line)) {
      ++line_number;
      if (line.empty()) continue;
      const auto row = nlohmann::json::parse(line);
      if (!row.at("received_ns").is_number_integer()) {
        throw std::runtime_error("expected an integer received_ns");
      }
      pipeline.publish(qflow::normalize_equities(row.at("payload"),
                                                row.at("received_ns").get<qflow::TimestampNs>()));
      ++batches;
    }
    if (input.bad()) throw std::runtime_error("cannot read equities recording");
    if (batches == 0) throw std::runtime_error("recording contains no market data");
    pipeline.finish();
    std::cout << "batches=" << batches << '\n';
    pipeline.report();
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "line " << line_number << ": " << e.what() << '\n';
    return 1;
  }
}
