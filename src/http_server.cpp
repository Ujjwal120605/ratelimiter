#include "http_server.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>

#include <nlohmann/json.hpp>

namespace ratelimiter {

namespace {
constexpr std::size_t kMaxLatencySamples = 1000;
constexpr std::int64_t kMetricsPushIntervalMs = 500;
constexpr int kHttpStatusOk = 200;
constexpr int kHttpStatusBadRequest = 400;
constexpr int kHttpStatusTooManyRequests = 429;
constexpr int kHttpStatusServiceUnavailable = 503;
constexpr int kPrecisionScale = 100;

void SetCorsHeaders(crow::response& response) {
  response.set_header("Access-Control-Allow-Origin", "*");
  response.set_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  response.set_header("Access-Control-Allow-Headers", "Content-Type");
}
}  // namespace

HttpServer::HttpServer(std::shared_ptr<TokenBucket> bucket, GatewayConfig config, std::uint16_t port)
    : bucket_(std::move(bucket)), config_(std::move(config)), port_(port) {
  RegisterRoutes();
}

void HttpServer::Start() {
  running_.store(true);
  metrics_thread_ = std::thread(&HttpServer::PushMetrics, this);
  app_.port(port_).multithreaded().run();
}

void HttpServer::Stop() {
  running_.store(false);
  if (metrics_thread_.joinable()) {
    metrics_thread_.join();
  }
  app_.stop();
}

void HttpServer::RegisterRoutes() {
  CROW_ROUTE(app_, "/check").methods(crow::HTTPMethod::Post, crow::HTTPMethod::Options)(
      [this](const crow::request& req) {
        if (req.method == crow::HTTPMethod::Options) {
          crow::response response(kHttpStatusOk);
          SetCorsHeaders(response);
          return response;
        }

        nlohmann::json body = nlohmann::json::parse(req.body, nullptr, false);
        if (body.is_discarded() || !body.contains("subject_key") || !body.contains("tier")) {
          crow::response response(kHttpStatusBadRequest);
          SetCorsHeaders(response);
          response.set_header("Content-Type", "application/json");
          response.body = nlohmann::json({{"error", "missing subject_key or tier"}}).dump();
          return response;
        }

        const std::string subject_key = body["subject_key"].get<std::string>();
        const std::string tier = body["tier"].get<std::string>();

        std::unordered_map<std::string, TierRule> tier_map;
        tier_map.reserve(config_.tiers.size());
        for (const auto& tier_rule : config_.tiers) {
          tier_map.emplace(tier_rule.name, tier_rule);
        }

        const auto tier_it = tier_map.find(tier);
        if (tier_it == tier_map.end()) {
          crow::response response(kHttpStatusBadRequest);
          SetCorsHeaders(response);
          response.set_header("Content-Type", "application/json");
          response.body = nlohmann::json({{"error", "unknown tier"}}).dump();
          return response;
        }

        const auto start = std::chrono::steady_clock::now();
        const auto result = bucket_->Allow(subject_key);
        const auto end = std::chrono::steady_clock::now();

        const double latency_ms = std::chrono::duration<double, std::milli>(end - start).count();
        {
          std::lock_guard<std::mutex> lock(metrics_mutex_);
          if (latency_samples_.size() >= kMaxLatencySamples) {
            latency_samples_.erase(latency_samples_.begin());
          }
          latency_samples_.push_back(latency_ms);
        }

        total_requests_.fetch_add(1, std::memory_order_relaxed);

        if (result.code != TokenBucketErrorCode::kOk) {
          crow::response response(kHttpStatusServiceUnavailable);
          SetCorsHeaders(response);
          response.set_header("Content-Type", "application/json");
          response.body = nlohmann::json(
                              {{"error", "upstream store failure"}, {"detail", result.message}})
                              .dump();
          return response;
        }

        const int tokens_remaining = static_cast<int>(result.value.tokens_remaining);
        if (result.value.allowed) {
          crow::response response(kHttpStatusOk);
          SetCorsHeaders(response);
          response.set_header("Content-Type", "application/json");
          response.body = nlohmann::json({{"allowed", true},
                                          {"tokens_remaining", tokens_remaining},
                                          {"subject_key", subject_key},
                                          {"tier", tier}})
                              .dump();
          return response;
        }

        blocked_requests_.fetch_add(1, std::memory_order_relaxed);
        crow::response response(kHttpStatusTooManyRequests);
        SetCorsHeaders(response);
        response.set_header("Content-Type", "application/json");
        response.body = nlohmann::json({{"allowed", false},
                                        {"tokens_remaining", 0},
                                        {"retry_after_seconds", tier_it->second.window_seconds},
                                        {"subject_key", subject_key},
                                        {"tier", tier}})
                            .dump();
        return response;
      });

  CROW_ROUTE(app_, "/metrics").methods(crow::HTTPMethod::Get, crow::HTTPMethod::Options)([this](
                                                                                               const crow::request& req) {
    if (req.method == crow::HTTPMethod::Options) {
      crow::response response(kHttpStatusOk);
      SetCorsHeaders(response);
      return response;
    }

    std::lock_guard<std::mutex> lock(metrics_mutex_);

    const std::uint64_t total = total_requests_.load(std::memory_order_relaxed);
    const std::uint64_t blocked = blocked_requests_.load(std::memory_order_relaxed);
    const double block_rate_pct =
        total == 0 ? 0.0 : (static_cast<double>(blocked) / static_cast<double>(total)) * 100.0;
    const double p99 = ComputeP99();

    crow::response response(kHttpStatusOk);
    SetCorsHeaders(response);
    response.set_header("Content-Type", "application/json");
    response.body = nlohmann::json({{"total_requests", total},
                                    {"blocked_requests", blocked},
                                    {"block_rate_pct", RoundTwoDecimals(block_rate_pct)},
                                    {"latency_p99_ms", RoundTwoDecimals(p99)}})
                        .dump();
    return response;
  });
}

void HttpServer::PushMetrics() {
  while (running_.load()) {
    std::uint64_t total = 0;
    std::uint64_t blocked = 0;
    double block_rate_pct = 0.0;
    double p99 = 0.0;

    {
      std::lock_guard<std::mutex> lock(metrics_mutex_);
      total = total_requests_.load(std::memory_order_relaxed);
      blocked = blocked_requests_.load(std::memory_order_relaxed);
      block_rate_pct =
          total == 0 ? 0.0 : (static_cast<double>(blocked) / static_cast<double>(total)) * 100.0;
      p99 = ComputeP99();
    }

    std::printf("[METRICS] total=%llu blocked=%llu block_rate=%.2f%% p99=%.2fms\n",
                static_cast<unsigned long long>(total),
                static_cast<unsigned long long>(blocked),
                block_rate_pct,
                p99);
    std::this_thread::sleep_for(std::chrono::milliseconds(kMetricsPushIntervalMs));
  }
}

double HttpServer::ComputeP99() const {
  if (latency_samples_.empty()) {
    return 0.0;
  }

  std::vector<double> sorted = latency_samples_;
  std::sort(sorted.begin(), sorted.end());

  const std::size_t idx = static_cast<std::size_t>(
      std::ceil(0.99 * static_cast<double>(sorted.size())) - 1.0);
  const std::size_t clamped_idx = std::min(idx, sorted.size() - 1);
  return sorted[clamped_idx];
}

double HttpServer::RoundTwoDecimals(double value) {
  return std::round(value * static_cast<double>(kPrecisionScale)) /
         static_cast<double>(kPrecisionScale);
}

}  // namespace ratelimiter
