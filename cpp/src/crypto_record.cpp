#include <chrono>
#include <cctype>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include <boost/asio/connect.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <nlohmann/json.hpp>
#include <openssl/ssl.h>

#include "qflow/crypto_book.hpp"

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ws = beast::websocket;
using tcp = asio::ip::tcp;
using Json = nlohmann::json;

static std::string snapshot(asio::io_context& io, asio::ssl::context& tls,
                            const std::string& symbol) {
  tcp::resolver resolver(io);
  beast::ssl_stream<beast::tcp_stream> stream(io, tls);
  if (!SSL_set_tlsext_host_name(stream.native_handle(), "api.binance.com"))
    throw std::runtime_error("TLS SNI failed");
  stream.set_verify_callback(asio::ssl::host_name_verification("api.binance.com"));
  beast::get_lowest_layer(stream).connect(resolver.resolve("api.binance.com", "443"));
  stream.handshake(asio::ssl::stream_base::client);
  http::request<http::empty_body> req{http::verb::get,
      "/api/v3/depth?symbol=" + symbol + "&limit=1000", 11};
  req.set(http::field::host, "api.binance.com");
  req.set(http::field::user_agent, "QFlow/0.1");
  http::write(stream, req);
  beast::flat_buffer buffer;
  http::response<http::string_body> response;
  http::read(stream, buffer, response);
  if (response.result() != http::status::ok)
    throw std::runtime_error("snapshot HTTP " + std::to_string(response.result_int()));
  beast::error_code ec;
  stream.shutdown(ec);
  return response.body();
}

static std::int64_t now_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: qflow_crypto_record SYMBOL output.jsonl\n"
              << "example: qflow_crypto_record BTCUSDT data/btcusdt.jsonl\n";
    return 2;
  }
  try {
    const std::string symbol = argv[1];
    for (char c : symbol)
      if (!std::isalnum(static_cast<unsigned char>(c)) ||
          (std::isalpha(static_cast<unsigned char>(c)) && !std::isupper(static_cast<unsigned char>(c))))
        throw std::runtime_error("symbol must be uppercase alphanumeric");
    std::ofstream out(argv[2], std::ios::app);
    if (!out) throw std::runtime_error("cannot open output");
    asio::io_context io;
    asio::ssl::context tls(asio::ssl::context::tls_client);
    tls.set_default_verify_paths();
    tls.set_verify_mode(asio::ssl::verify_peer);
    tcp::resolver resolver(io);
    ws::stream<beast::ssl_stream<beast::tcp_stream>> stream(io, tls);
    if (!SSL_set_tlsext_host_name(stream.next_layer().native_handle(), "stream.binance.com"))
      throw std::runtime_error("TLS SNI failed");
    stream.next_layer().set_verify_callback(
        asio::ssl::host_name_verification("stream.binance.com"));
    beast::get_lowest_layer(stream).connect(resolver.resolve("stream.binance.com", "9443"));
    stream.next_layer().handshake(asio::ssl::stream_base::client);
    stream.handshake("stream.binance.com", "/stream?streams=" + symbol + "@trade/" + symbol + "@depth@100ms");

    qflow::CryptoBook book;
    std::string error;
    // Stream first, then snapshot. The first diff may predate the snapshot;
    // stale updates are ignored by apply_crypto_depth.
    const auto snap = snapshot(io, tls, symbol);
    if (!qflow::load_crypto_snapshot(book, snap, &error)) throw std::runtime_error(error);
    out << Json{{"kind", "snapshot"}, {"received_ns", now_ns()},
                {"payload", Json::parse(snap)}} << '\n';
    for (;;) {
      beast::flat_buffer buffer;
      stream.read(buffer);
      const auto received = now_ns();
      const std::string raw = beast::buffers_to_string(buffer.data());
      const Json message = Json::parse(raw);
      out << Json{{"kind", "stream"}, {"received_ns", received},
                  {"payload", message}} << '\n';
      out.flush();
      if (message.contains("data") && message["data"].value("e", "") == "depthUpdate") {
        if (!qflow::apply_crypto_depth(book, message["data"].dump(), &error)) {
          std::cerr << "book reset: " << error << '\n';
          const auto fresh = snapshot(io, tls, symbol);
          if (!qflow::load_crypto_snapshot(book, fresh, &error)) throw std::runtime_error(error);
          out << Json{{"kind", "snapshot"}, {"received_ns", now_ns()},
                      {"payload", Json::parse(fresh)}} << '\n';
          out.flush();
        }
      }
    }
  } catch (const std::exception& e) {
    std::cerr << "crypto recorder: " << e.what() << '\n';
    return 1;
  }
}
