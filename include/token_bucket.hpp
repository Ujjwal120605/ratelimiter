#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

#include "redis_client.hpp"

namespace ratelimiter {

enum class TokenBucketErrorCode : std::uint8_t {
  kOk = 0,
  kInvalidConfig,
  kStorageError,
  kTimeError
};

template <typename T>
struct TokenBucketResult {
  TokenBucketErrorCode code{TokenBucketErrorCode::kOk};
  T value{};
  std::string message{};

  [[nodiscard]] bool ok() const { return code == TokenBucketErrorCode::kOk; }
};

struct TokenBucketDecision {
  bool allowed{false};
  double tokens_remaining{0.0};
};

struct TokenBucketConfig {
  double capacity{0.0};
  double refill_tokens_per_second{0.0};
  double request_cost{1.0};
  std::int64_t state_ttl_seconds{0};
};

class ITokenBucketStore {
 public:
  virtual ~ITokenBucketStore() = default;

  /**
   * @brief Read token count for a subject key.
   * @param key Subject key.
   * @return Token value or store error details.
   */
  virtual RedisResult<std::string> GetTokens(const std::string& key) = 0;

  /**
   * @brief Read last refill timestamp in milliseconds.
   * @param key Subject key.
   * @return Timestamp value or store error details.
   */
  virtual RedisResult<std::string> GetLastRefillMs(const std::string& key) = 0;

  /**
   * @brief Persist token count for a subject key.
   * @param key Subject key.
   * @param value Numeric token value as string.
   * @return Status indicating success or store error details.
   */
  virtual RedisResult<void> SetTokens(const std::string& key, const std::string& value) = 0;

  /**
   * @brief Persist last refill timestamp in milliseconds.
   * @param key Subject key.
   * @param value Timestamp value as string.
   * @return Status indicating success or store error details.
   */
  virtual RedisResult<void> SetLastRefillMs(const std::string& key, const std::string& value) = 0;

  /**
   * @brief Set key TTL for state lifecycle control.
   * @param key Subject key.
   * @param ttl_seconds Time-to-live in seconds.
   * @return Status indicating success or store error details.
   */
  virtual RedisResult<void> Expire(const std::string& key, std::int64_t ttl_seconds) = 0;
};

class RedisTokenBucketStore final : public ITokenBucketStore {
 public:
  /**
   * @brief Construct Redis-backed token bucket store adapter.
   * @param client Redis client reference used for hash commands.
   * @return Constructed RedisTokenBucketStore instance.
   */
  explicit RedisTokenBucketStore(RedisClient& client);

  RedisResult<std::string> GetTokens(const std::string& key) override;
  RedisResult<std::string> GetLastRefillMs(const std::string& key) override;
  RedisResult<void> SetTokens(const std::string& key, const std::string& value) override;
  RedisResult<void> SetLastRefillMs(const std::string& key, const std::string& value) override;
  RedisResult<void> Expire(const std::string& key, std::int64_t ttl_seconds) override;

 private:
  static constexpr const char* kTokensField = "tokens";
  static constexpr const char* kLastRefillMsField = "last_refill_ms";
  RedisClient& client_;
};

class TokenBucket {
 public:
  using ClockNowMsFn = std::function<std::int64_t()>;

  /**
   * @brief Construct token bucket with store adapter and config.
   * @param store Backing store for token bucket state.
   * @param config Token bucket configuration.
   * @param now_ms_fn Function returning current wall-clock milliseconds.
   * @return Constructed TokenBucket instance.
   */
  TokenBucket(ITokenBucketStore& store, TokenBucketConfig config, ClockNowMsFn now_ms_fn);

  /**
   * @brief Attempt to consume tokens for a given subject key.
   * @param subject_key Unique key for user/api key/client.
   * @return Allow/deny decision, remaining tokens, and status details.
   */
  TokenBucketResult<TokenBucketDecision> Allow(const std::string& subject_key);

 private:
  [[nodiscard]] bool IsConfigValid() const;
  static TokenBucketResult<double> ParseDouble(const std::string& raw, const char* field_name);
  static std::string ToFixedString(double value);

  ITokenBucketStore& store_;
  TokenBucketConfig config_;
  ClockNowMsFn now_ms_fn_;

  // Guards per-instance state transition: load -> refill -> decision -> persist.
  std::mutex mutex_;
};

}  // namespace ratelimiter
