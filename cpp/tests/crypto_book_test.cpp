#include <cassert>
#include <string>

#include "qflow/crypto_book.hpp"

int main() {
  qflow::CryptoBook book;
  std::string error;
  assert(qflow::load_crypto_snapshot(book,
      R"({"lastUpdateId":10,"bids":[["100.0","2.0"]],"asks":[["101.0","3.0"]]})", &error));
  assert(qflow::apply_crypto_depth(book,
      R"({"U":10,"u":12,"b":[["100.0","0.0"],["99.0","4.0"]],"a":[]})", &error));
  assert(book.update_id == 12 && book.bids.count("100.0") == 0);
  assert(book.bids.at("99.0") == "4.0");
  assert(qflow::apply_crypto_depth(book,
      R"({"U":11,"u":12,"b":[],"a":[]})", &error));
  assert(!qflow::apply_crypto_depth(book,
      R"({"U":14,"u":14,"b":[],"a":[]})", &error));
  assert(!book.synchronized);
  assert(!qflow::apply_crypto_depth(book,
      R"({"U":13,"u":13,"b":[],"a":[]})", &error));
}
