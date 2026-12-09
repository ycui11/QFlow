#include "qflow/crypto_book.hpp"

#include <nlohmann/json.hpp>

namespace qflow {
namespace {
using Json = nlohmann::json;

void update_side(std::map<std::string, std::string>& side, const Json& levels) {
  for (const auto& level : levels) {
    const std::string price = level.at(0).get<std::string>();
    const std::string quantity = level.at(1).get<std::string>();
    if (std::stold(quantity) == 0.0L) side.erase(price);
    else side[price] = quantity;
  }
}

bool fail(std::string* error, const char* message) {
  if (error) *error = message;
  return false;
}
}  // namespace

bool load_crypto_snapshot(CryptoBook& book, const std::string& raw,
                          std::string* error) {
  try {
    const Json j = Json::parse(raw);
    CryptoBook next;
    next.update_id = j.at("lastUpdateId").get<std::uint64_t>();
    update_side(next.bids, j.at("bids"));
    update_side(next.asks, j.at("asks"));
    next.synchronized = true;
    book = std::move(next);
    return true;
  } catch (const std::exception& e) {
    if (error) *error = e.what();
    return false;
  }
}

bool apply_crypto_depth(CryptoBook& book, const std::string& raw,
                        std::string* error) {
  if (!book.synchronized) return fail(error, "snapshot required");
  try {
    const Json j = Json::parse(raw);
    const auto first = j.at("U").get<std::uint64_t>();
    const auto last = j.at("u").get<std::uint64_t>();
    if (first > last) return fail(error, "invalid update range");
    if (last <= book.update_id) return true;
    if (first > book.update_id + 1) {
      book.synchronized = false;
      return fail(error, "depth sequence gap");
    }
    update_side(book.bids, j.at("b"));
    update_side(book.asks, j.at("a"));
    book.update_id = last;
    return true;
  } catch (const std::exception& e) {
    if (error) *error = e.what();
    return false;
  }
}
}  // namespace qflow
