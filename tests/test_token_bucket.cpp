#include "token_bucket.hpp"

#include <unordered_map>

#include <gtest/gtest.h>

namespace ratelimiter {
namespace {

class InMemoryTokenBucketStore final : public ITokenBucketStore {
 public:
  RedisResult<std::string> GetTokens(const std::string& key) override {
    return {RedisErrorCode::kOk, GetFieldValue(key, kTokensField), {}};
  }

  RedisResult<std::string> GetLastRefillMs(const std::string& key) override {
    return {RedisErrorCode::kOk, GetFieldValue(key, kLastRefillMsField), {}};
  }

  RedisResult<void> SetTokens(const std::string& key, const std::string& value) override {
    data_[key][kTokensField] = value;
    return {};
  }

  RedisResult<void> SetLastRefillMs(const std::string& key, const std::string& value) override {
    data_[key][kLastRefillMsField] = value;
    return {};
  }

  RedisResult<void> Expire(const std::string& key, std::int64_t ttl_seconds) override {
    ttl_seconds_[key] = ttl_seconds;
    return {};
  }

 private:
  static constexpr const char* kTokensField = "tokens";
  static constexpr const char* kLastRefillMsField = "last_refill_ms";

  std::string GetFieldValue(const std::string& key, const std::string& field) const {
    const auto key_it = data_.find(key);
    if (key_it == data_.end()) {
      return "";
    }
    const auto field_it = key_it->second.find(field);
    if (field_it == key_it->second.end()) {
      return "";
    }
    return field_it->second;
  }

  std::unordered_map<std::string, std::unordered_map<std::string, std::string>> data_{};
  std::unordered_map<std::string, std::int64_t> ttl_seconds_{};
};

class TokenBucketTest : public ::testing::Test {
 protected:
  static constexpr const char* kSubject = "user:123";

  TokenBucketConfig config_{.capacity = 10.0,
                            .refill_tokens_per_second = 1.0,
                            .request_cost = 1.0,
                            .state_ttl_seconds = 120};

  InMemoryTokenBucketStore store_{};
  std::int64_t now_ms_{0};
};

TEST_F(TokenBucketTest, AllowsUntilCapacityExhausted) {
  TokenBucket bucket(store_, config_, [this]() { return now_ms_; });

  for (int i = 0; i < 10; ++i) {
    const auto result = bucket.Allow(kSubject);
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value.allowed);
  }

  const auto denied = bucket.Allow(kSubject);
  ASSERT_TRUE(denied.ok());
  EXPECT_FALSE(denied.value.allowed);
}

TEST_F(TokenBucketTest, RefillsAfterElapsedTime) {
  TokenBucket bucket(store_, config_, [this]() { return now_ms_; });

  for (int i = 0; i < 10; ++i) {
    const auto result = bucket.Allow(kSubject);
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value.allowed);
  }

  now_ms_ = 3000;
  const auto partially_refilled = bucket.Allow(kSubject);
  ASSERT_TRUE(partially_refilled.ok());
  EXPECT_TRUE(partially_refilled.value.allowed);

  now_ms_ = 10000;
  const auto fully_refilled = bucket.Allow(kSubject);
  ASSERT_TRUE(fully_refilled.ok());
  EXPECT_TRUE(fully_refilled.value.allowed);
  EXPECT_LT(fully_refilled.value.tokens_remaining, config_.capacity);
}

}  // namespace
}  // namespace ratelimiter
