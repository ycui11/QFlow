#include <fstream>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

#include "qflow/crypto_book.hpp"

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: qflow_crypto_replay recording.jsonl\n";
    return 2;
  }
  std::ifstream in(argv[1]);
  if (!in) {
    std::cerr << "cannot open recording\n";
    return 1;
  }
  qflow::CryptoBook book;
  std::string line, error;
  std::size_t snapshots = 0, depth = 0, trades = 0, gaps = 0, line_no = 0;
  try {
    while (std::getline(in, line)) {
      ++line_no;
      if (line.empty()) continue;
      const auto row = nlohmann::json::parse(line);
      if (row.at("kind") == "snapshot") {
        if (!qflow::load_crypto_snapshot(book, row.at("payload").dump(), &error))
          throw std::runtime_error(error);
        ++snapshots;
      } else if (row.at("kind") == "stream") {
        const auto& data = row.at("payload").at("data");
        const auto event = data.value("e", "");
        if (event == "trade") ++trades;
        else if (event == "depthUpdate") {
          ++depth;
          if (!qflow::apply_crypto_depth(book, data.dump(), &error)) ++gaps;
        }
      }
    }
    std::cout << "snapshots=" << snapshots << " depth=" << depth
              << " trades=" << trades << " gaps=" << gaps
              << " last_update_id=" << book.update_id
              << " synchronized=" << book.synchronized << '\n';
    return gaps == 0 && snapshots > 0 ? 0 : 1;
  } catch (const std::exception& e) {
    std::cerr << "line " << line_no << ": " << e.what() << '\n';
    return 1;
  }
}
