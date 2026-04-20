#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "config_loader.hpp"
#include "http_server.hpp"
#include "redis_client.hpp"
#include "token_bucket.hpp"

namespace {

constexpr std::uint16_t kDefaultPort = 18080;
constexpr const char* kDefaultConfigPath = "config/rules.json";
constexpr const char* kDefaultRedisHost = "127.0.0.1";
constexpr std::uint16_t kDefaultRedisPort = 6379;

constexpr const char* kLogConfig = "[CONFIG] ";
constexpr const char* kLogRedis = "[REDIS ] ";
constexpr const char* kLogHttp = "[HTTP  ] ";
constexpr const char* kLogError = "[ERROR] ";
constexpr const char* kLogShutdown = "[SHUTDOWN] ";

std::weak_ptr<ratelimiter::HttpServer> g_server;
std::atomic<bool> g_signal_seen{false};

void PrintUsage() {
  std::cerr << "Usage: ratelimiter [--port N] [--config PATH]\n"
            << "                   [--redis-host HOST] [--redis-port N]\n";
}

bool ParseUint16(const std::string& text, std::uint16_t* out) {
  if (out == nullptr || text.empty()) {
    return false;
  }
  char* end = nullptr;
  const unsigned long value = std::strtoul(text.c_str(), &end, 10);
  if (end == nullptr || *end != '\0' || value > 65535UL) {
    return false;
  }
  *out = static_cast<std::uint16_t>(value);
  return true;
}

void HandleSignal(int) {
  if (g_signal_seen.exchange(true)) {
    return;
  }
  std::cout << "\n" << kLogShutdown << "Signal received, stopping...\n";
  const std::shared_ptr<ratelimiter::HttpServer> server = g_server.lock();
  if (server) {
    server->Stop();
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    std::uint16_t port = kDefaultPort;
    std::string config_path = kDefaultConfigPath;
    std::string redis_host = kDefaultRedisHost;
    std::uint16_t redis_port = kDefaultRedisPort;

    for (int i = 1; i < argc; ++i) {
      const std::string arg = argv[i];
      if (arg == "--port") {
        if (i + 1 >= argc || !ParseUint16(argv[i + 1], &port)) {
          PrintUsage();
          return EXIT_FAILURE;
        }
        ++i;
      } else if (arg == "--config") {
        if (i + 1 >= argc) {
          PrintUsage();
          return EXIT_FAILURE;
        }
        config_path = argv[++i];
      } else if (arg == "--redis-host") {
        if (i + 1 >= argc) {
          PrintUsage();
          return EXIT_FAILURE;
        }
        redis_host = argv[++i];
      } else if (arg == "--redis-port") {
        if (i + 1 >= argc || !ParseUint16(argv[i + 1], &redis_port)) {
          PrintUsage();
          return EXIT_FAILURE;
        }
        ++i;
      } else {
        PrintUsage();
        return EXIT_FAILURE;
      }
    }

    std::cout << "╔══════════════════════════════════════╗\n";
    std::cout << "║   RATELIMITER API GATEWAY v1.0.0    ║\n";
    std::cout << "╚══════════════════════════════════════╝\n";
    std::cout << kLogConfig << "Loading: " << config_path << "\n";
    std::cout << kLogRedis << "Connecting: " << redis_host << ":" << redis_port << "\n";
    std::cout << kLogHttp << "Listening on port " << port << "\n";

    auto redis = std::make_shared<ratelimiter::RedisClient>(redis_host, static_cast<int>(redis_port));
    const ratelimiter::RedisResult<void> connect_result = redis->Connect();
    if (!connect_result.ok()) {
      std::cerr << kLogError << "Redis connection failed: " << connect_result.message << "\n";
      return EXIT_FAILURE;
    }

    ratelimiter::ConfigLoader loader;
    ratelimiter::ConfigResult<ratelimiter::GatewayConfig> config_result = loader.LoadFromFile(config_path);
    if (!config_result.ok()) {
      std::cerr << kLogError << "Config load failed: " << config_result.message << "\n";
      return EXIT_FAILURE;
    }
    ratelimiter::GatewayConfig config = std::move(config_result.value);

    ratelimiter::TokenBucketConfig tb_cfg;
    tb_cfg.capacity = 100;
    tb_cfg.refill_tokens_per_second = 10.0;
    tb_cfg.request_cost = 1;
    tb_cfg.state_ttl_seconds = 3600;

    auto store = std::make_shared<ratelimiter::RedisTokenBucketStore>(*redis);
    auto bucket = std::make_shared<ratelimiter::TokenBucket>(
        *store,
        tb_cfg,
        []() -> std::int64_t {
          const auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now());
          return now.time_since_epoch().count();
        });

    auto server = std::make_shared<ratelimiter::HttpServer>(bucket, std::move(config), port);
    g_server = server;

    std::signal(SIGINT, HandleSignal);
    std::signal(SIGTERM, HandleSignal);

    server->Start();

    std::cout << kLogShutdown << "Gateway stopped. Goodbye.\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& ex) {
    std::cerr << "[FATAL] Unhandled exception: " << ex.what() << "\n";
    return EXIT_FAILURE;
  }
}
