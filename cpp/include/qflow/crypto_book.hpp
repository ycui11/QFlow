#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "qflow/types.hpp"

namespace qflow {

// Binance Spot depth quantities and prices are decimal strings. Keep the
// original decimal representation until a symbol's filters are known.
struct CryptoBook {
  std::map<std::string, std::string> bids;
  std::map<std::string, std::string> asks;
  std::uint64_t update_id{0};
  bool synchronized{false};
};

// Accepts Binance REST depth snapshots and WebSocket diff-depth payloads.
// A gap invalidates the book; the caller must fetch another snapshot.
bool load_crypto_snapshot(CryptoBook& book, const std::string& json,
                          std::string* error = nullptr);
bool apply_crypto_depth(CryptoBook& book, const std::string& json,
                        std::string* error = nullptr);

}  // namespace qflow
