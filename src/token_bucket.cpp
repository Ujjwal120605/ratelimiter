#include "token_bucket.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>

namespace ratelimiter {

namespace {
constexpr double kMillisecondsPerSecond = 1000.0;
constexpr int kDoublePrintBufferSize = 64;
}  // namespace

RedisTokenBucketStore::RedisTokenBucketStore(RedisClient& client) : client_(client) {}

RedisResult<std::string> RedisTokenBucketStore::GetTokens(const std::string& key) {
  return client_.HGet(key, kTokensField);
}

RedisResult<std::string> RedisTokenBucketStore::GetLastRefillMs(const std::string& key) {
  return client_.HGet(key, kLastRefillMsField);
}

RedisResult<void> RedisTokenBucketStore::SetTokens(const std::string& key, const std::string& value) {
  return client_.HSet(key, kTokensField, value);
}

RedisResult<void> RedisTokenBucketStore::SetLastRefillMs(const std::string& key,
                                                         const std::string& value) {
  return client_.HSet(key, kLastRefillMsField, value);
}

RedisResult<void> RedisTokenBucketStore::Expire(const std::string& key, std::int64_t ttl_seconds) {
  return client_.Expire(key, ttl_seconds);
}

TokenBucket::TokenBucket(ITokenBucketStore& store, TokenBucketConfig config, ClockNowMsFn now_ms_fn)
    : store_(store), config_(config), now_ms_fn_(std::move(now_ms_fn)) {}

TokenBucketResult<TokenBucketDecision> TokenBucket::Allow(const std::string& subject_key) {
  if (!IsConfigValid()) {
    return {TokenBucketErrorCode::kInvalidConfig, {}, "Invalid token bucket config"};
  }
  if (!now_ms_fn_) {
    return {TokenBucketErrorCode::kTimeError, {}, "Clock function is not set"};
  }

  std::lock_guard<std::mutex> lock(mutex_);

  const std::int64_t now_ms = now_ms_fn_();
  if (now_ms < 0) {
    return {TokenBucketErrorCode::kTimeError, {}, "Clock returned negative timestamp"};
  }

  double tokens = config_.capacity;
  std::int64_t last_refill_ms = now_ms;

  const RedisResult<std::string> tokens_raw = store_.GetTokens(subject_key);
  if (!tokens_raw.ok()) {
    return {TokenBucketErrorCode::kStorageError, {}, tokens_raw.message};
  }
  if (!tokens_raw.value.empty()) {
    const TokenBucketResult<double> parsed = ParseDouble(tokens_raw.value, "tokens");
    if (!parsed.ok()) {
      return {parsed.code, {}, parsed.message};
    }
    tokens = std::clamp(parsed.value, 0.0, config_.capacity);
  }

  const RedisResult<std::string> last_refill_raw = store_.GetLastRefillMs(subject_key);
  if (!last_refill_raw.ok()) {
    return {TokenBucketErrorCode::kStorageError, {}, last_refill_raw.message};
  }
  if (!last_refill_raw.value.empty()) {
    const TokenBucketResult<double> parsed = ParseDouble(last_refill_raw.value, "last_refill_ms");
    if (!parsed.ok()) {
      return {parsed.code, {}, parsed.message};
    }
    const auto parsed_timestamp = static_cast<std::int64_t>(parsed.value);
    if (parsed_timestamp >= 0) {
      last_refill_ms = parsed_timestamp;
    }
  }

  const std::int64_t elapsed_ms = std::max<std::int64_t>(0, now_ms - last_refill_ms);
  const double refill_per_ms = config_.refill_tokens_per_second / kMillisecondsPerSecond;
  const double refilled = tokens + (static_cast<double>(elapsed_ms) * refill_per_ms);
  double available = std::clamp(refilled, 0.0, config_.capacity);

  bool allowed = false;
  if (available >= config_.request_cost) {
    available -= config_.request_cost;
    allowed = true;
  }

  const RedisResult<void> set_tokens =
      store_.SetTokens(subject_key, ToFixedString(available));
  if (!set_tokens.ok()) {
    return {TokenBucketErrorCode::kStorageError, {}, set_tokens.message};
  }

  const RedisResult<void> set_last_refill =
      store_.SetLastRefillMs(subject_key, std::to_string(now_ms));
  if (!set_last_refill.ok()) {
    return {TokenBucketErrorCode::kStorageError, {}, set_last_refill.message};
  }

  const RedisResult<void> set_ttl = store_.Expire(subject_key, config_.state_ttl_seconds);
  if (!set_ttl.ok()) {
    return {TokenBucketErrorCode::kStorageError, {}, set_ttl.message};
  }

  return {TokenBucketErrorCode::kOk, {allowed, available}, {}};
}

bool TokenBucket::IsConfigValid() const {
  return config_.capacity > 0.0 &&
         config_.refill_tokens_per_second > 0.0 &&
         config_.request_cost > 0.0 &&
         config_.request_cost <= config_.capacity &&
         config_.state_ttl_seconds > 0;
}

TokenBucketResult<double> TokenBucket::ParseDouble(const std::string& raw, const char* field_name) {
  if (raw.empty()) {
    return {TokenBucketErrorCode::kOk, 0.0, {}};
  }

  double value = 0.0;
  const char* first = raw.data();
  const char* last = raw.data() + raw.size();
  const auto parsed = std::from_chars(first, last, value);
  if (parsed.ec != std::errc() || parsed.ptr != last || !std::isfinite(value)) {
    return {TokenBucketErrorCode::kStorageError, 0.0, std::string("Invalid numeric field: ") + field_name};
  }
  return {TokenBucketErrorCode::kOk, value, {}};
}

std::string TokenBucket::ToFixedString(double value) {
  char buffer[kDoublePrintBufferSize] = {0};
  const int bytes = std::snprintf(buffer, sizeof(buffer), "%.10f", value);
  if (bytes <= 0) {
    return "0.0";
  }
  return std::string(buffer, static_cast<std::size_t>(bytes));
}

}  // namespace ratelimiter
