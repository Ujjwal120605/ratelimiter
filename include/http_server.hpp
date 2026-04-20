#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "crow.h"

#include "config_loader.hpp"
#include "token_bucket.hpp"

namespace ratelimiter {

class HttpServer {
 public:
  /**
   * @brief Construct HTTP server with rate-limiter dependency and config.
   * @param bucket Shared token bucket instance used for allow checks.
   * @param config Gateway configuration with tier rules.
   * @param port Listening port for Crow server.
   * @return Constructed HttpServer instance.
   */
  HttpServer(std::shared_ptr<TokenBucket> bucket, GatewayConfig config, std::uint16_t port);

  /**
   * @brief Start the HTTP and WebSocket services on configured port.
   * @return No return value.
   */
  void Start();

  /**
   * @brief Stop metric thread and signal Crow shutdown.
   * @return No return value.
   */
  void Stop();

 private:
  void RegisterRoutes();
  void PushMetrics();
  double ComputeP99() const;
  static double RoundTwoDecimals(double value);

  std::shared_ptr<TokenBucket> bucket_;
  GatewayConfig config_;
  crow::SimpleApp app_;
  std::uint16_t port_;
  std::atomic<bool> running_{false};
  std::thread metrics_thread_;

  // Guards: latency_samples_, and consistent metric snapshots for p99/block-rate computation.
  mutable std::mutex metrics_mutex_;
  std::atomic<std::uint64_t> total_requests_{0};
  std::atomic<std::uint64_t> blocked_requests_{0};
  std::vector<double> latency_samples_{};
};

}  // namespace ratelimiter
