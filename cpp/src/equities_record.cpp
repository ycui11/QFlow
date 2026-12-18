#include "qflow/equities.hpp"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <nlohmann/json.hpp>

namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace ws = beast::websocket;
using asio::ip::tcp;
using Json = nlohmann::json;
using Stream = ws::stream<beast::ssl_stream<beast::tcp_stream>>;
using namespace std::chrono_literals;

constexpr char host[] = "stream.data.alpaca.markets";

// Beast's WebSocket deadlines apply to asynchronous operations.
template <typename Start>
void run_io(asio::io_context& io, Start start) {
  beast::error_code result;
  bool completed = false;
  io.restart();
  start([&](beast::error_code error, auto&&...) {
    result = error;
    completed = true;
  });
  while (!completed) io.run_one();
  if (result) throw boost::system::system_error(result);
}

void send(asio::io_context& io, Stream& stream, const Json& message) {
  const auto payload = message.dump();
  run_io(io, [&](auto done) { stream.async_write(asio::buffer(payload), done); });
}

std::string receive(asio::io_context& io, Stream& stream) {
  beast::flat_buffer buffer;
  run_io(io, [&](auto done) { stream.async_read(buffer, done); });
  return beast::buffers_to_string(buffer.data());
}

Json parse_batch(const std::string& raw) {
  // Do not include the original server payload in diagnostics.
  auto batch = Json::parse(raw, nullptr, false);
  if (!batch.is_array() || batch.empty()) {
    throw std::runtime_error("expected a non-empty Alpaca message array");
  }
  for (const auto& message : batch) {
    if (!message.is_object()) throw std::runtime_error("invalid Alpaca message");
    if (message.value("T", "") == "error") {
      throw std::runtime_error("Alpaca rejected the session (code " +
                               message.value("code", Json(nullptr)).dump() + ")");
    }
  }
  return batch;
}

void expect_success(asio::io_context& io, Stream& stream, const char* expected) {
  const auto batch = parse_batch(receive(io, stream));
  if (batch.front().value("T", "") != "success" ||
      batch.front().value("msg", "") != expected) {
    throw std::runtime_error(std::string("expected Alpaca response: ") + expected);
  }
}

void session(const std::string& symbol, const char* key, const char* secret,
             std::ostream* output) {
  const std::string target = symbol == "FAKEPACA" ? "/v2/test" : "/v2/iex";
  asio::io_context io;
  asio::ssl::context tls(asio::ssl::context::tls_client);
  tls.set_default_verify_paths();
  tls.set_verify_mode(asio::ssl::verify_peer);

  tcp::resolver resolver(io);
  Stream stream(io, tls);
  if (!SSL_set_tlsext_host_name(stream.next_layer().native_handle(), host)) {
    throw std::runtime_error("cannot set Alpaca TLS server name");
  }
  stream.next_layer().set_verify_callback(asio::ssl::host_name_verification(host));
  std::cerr << "Connecting to " << host << target << '\n';
  const auto endpoints = resolver.resolve(host, "443");
  auto& tcp_stream = beast::get_lowest_layer(stream);
  tcp_stream.expires_after(10s);
  run_io(io, [&](auto done) { tcp_stream.async_connect(endpoints, done); });
  tcp_stream.expires_after(10s);
  run_io(io, [&](auto done) {
    stream.next_layer().async_handshake(asio::ssl::stream_base::client, done);
  });
  tcp_stream.expires_never();
  stream.set_option(ws::stream_base::timeout{10s, 10s, false});
  stream.control_callback([](ws::frame_type type, beast::string_view) {
    if (type == ws::frame_type::pong) std::cerr << "Alpaca heartbeat pong\n";
  });
  stream.read_message_max(8 * 1024 * 1024);
  stream.text(true);
  run_io(io, [&](auto done) { stream.async_handshake(host, target, done); });
  expect_success(io, stream, "connected");
  std::cerr << "Alpaca WebSocket connected\n";
  if (!output) return;

  send(io, stream, {{"action", "auth"}, {"key", key}, {"secret", secret}});
  expect_success(io, stream, "authenticated");
  send(io, stream, {{"action", "subscribe"}, {"trades", {symbol}}, {"quotes", {symbol}}});

  qflow::EquityPipeline pipeline(std::cerr, std::nullopt, true);
  bool subscribed = false;
  for (;;) {
    const auto raw = receive(io, stream);
    const auto received = std::chrono::system_clock::now().time_since_epoch();
    const auto batch = parse_batch(raw);
    Json events = Json::array();
    for (const auto& message : batch) {
      const auto type = message.value("T", "");
      if (type == "subscription") {
        const auto requested = Json::array({symbol});
        if (message.value("trades", Json::array()) != requested ||
            message.value("quotes", Json::array()) != requested) {
          throw std::runtime_error("Alpaca did not confirm both subscriptions");
        }
        // Idle streams get a ping at 15 s; no inbound frame by 30 s triggers reconnect.
        stream.set_option(ws::stream_base::timeout{10s, 30s, true});
        subscribed = true;
        std::cerr << "Subscribed to " << symbol << " trades and quotes\n";
      } else if (type == "t" || type == "q") {
        if (!subscribed || message.at("S") != symbol)
          throw std::runtime_error("unexpected data before confirmation or wrong symbol");
        events.push_back(message);
      }
    }
    if (!events.empty()) {
      const auto timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(received).count();
      auto normalized = qflow::normalize_equities(events, timestamp);
      *output << Json{{"received_ns", timestamp}, {"payload", std::move(events)}}.dump()
              << '\n' << std::flush;
      if (!*output) throw std::runtime_error("cannot write equities recording");
      pipeline.publish(std::move(normalized));
    }
  }
}
}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 2 && std::string(argv[1]) == "--probe") {
      session("FAKEPACA", nullptr, nullptr, nullptr);
      return 0;
    }
    if (argc != 3) {
      std::cerr << "usage: qflow_equities_record --probe | SYMBOL output.jsonl\n";
      return 2;
    }
    const std::string symbol = argv[1];
    if (symbol.empty() || symbol.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") !=
                              std::string::npos) {
      throw std::runtime_error("expected an uppercase stock symbol");
    }
    const char* key = std::getenv("APCA_API_KEY_ID");
    const char* secret = std::getenv("APCA_API_SECRET_KEY");
    if (!key || !*key || !secret || !*secret) {
      throw std::runtime_error("set APCA_API_KEY_ID and APCA_API_SECRET_KEY");
    }
    std::ofstream output(argv[2], std::ios::app);
    if (!output) throw std::runtime_error("cannot open equities recording");
    for (;;) {
      try {
        session(symbol, key, secret, &output);
      } catch (const boost::system::system_error& e) {
        std::cerr << "Alpaca connection lost: " << e.code().message()
                  << "; retrying in 3 seconds\n";
        std::this_thread::sleep_for(3s);
      }
    }
  } catch (const std::exception& e) {
    std::cerr << "equities recorder: " << e.what() << '\n';
    return 1;
  }
}
