#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct redisContext;
struct redisReply;

namespace ratelimiter {

enum class RedisErrorCode : std::uint8_t {
  kOk = 0,
  kNotConnected,
  kConnectionFailed,
  kCommandFailed,
  kNullReply,
  kReplyTypeMismatch,
  kAllocationFailed
};

template <typename T>
struct RedisResult {
  RedisErrorCode code{RedisErrorCode::kOk};
  T value{};
  std::string message{};

  [[nodiscard]] bool ok() const { return code == RedisErrorCode::kOk; }
};

template <>
struct RedisResult<void> {
  RedisErrorCode code{RedisErrorCode::kOk};
  std::string message{};

  [[nodiscard]] bool ok() const { return code == RedisErrorCode::kOk; }
};

class RedisClient {
 public:
  /**
   * @brief Construct a Redis client with connection target.
   * @param host Redis host address.
   * @param port Redis TCP port.
   * @return Constructed RedisClient instance.
   */
  RedisClient(std::string host, int port);

  RedisClient(const RedisClient&) = delete;
  RedisClient& operator=(const RedisClient&) = delete;

  RedisClient(RedisClient&&) = delete;
  RedisClient& operator=(RedisClient&&) = delete;

  ~RedisClient();

  /**
   * @brief Open a connection to Redis.
   * @return Status indicating success or error details.
   */
  RedisResult<void> Connect();

  /**
   * @brief Close the current Redis connection if present.
   * @return Status indicating success or error details.
   */
  RedisResult<void> Disconnect();

  /**
   * @brief Recreate the Redis connection.
   * @return Status indicating success or error details.
   */
  RedisResult<void> Reconnect();

  /**
   * @brief Add a member to a sorted set with score.
   * @param key Sorted set key.
   * @param score Member score.
   * @param member Member value.
   * @return Status indicating success or error details.
   */
  RedisResult<void> ZAdd(const std::string& key, double score, const std::string& member);

  /**
   * @brief Query sorted-set members in score range.
   * @param key Sorted set key.
   * @param min_score Inclusive min score string.
   * @param max_score Inclusive max score string.
   * @return Vector of members or error details.
   */
  RedisResult<std::vector<std::string>> ZRangeByScore(
      const std::string& key, const std::string& min_score, const std::string& max_score);

  /**
   * @brief Fetch hash field value.
   * @param key Hash key.
   * @param field Hash field.
   * @return Field value (empty if not found) or error details.
   */
  RedisResult<std::string> HGet(const std::string& key, const std::string& field);

  /**
   * @brief Set hash field value.
   * @param key Hash key.
   * @param field Hash field.
   * @param value Value to store.
   * @return Status indicating success or error details.
   */
  RedisResult<void> HSet(
      const std::string& key, const std::string& field, const std::string& value);

  /**
   * @brief Set key expiration in seconds.
   * @param key Redis key.
   * @param ttl_seconds Time-to-live in seconds.
   * @return Status indicating success or error details.
   */
  RedisResult<void> Expire(const std::string& key, std::int64_t ttl_seconds);

  /**
   * @brief Execute a Lua script with keys and args.
   * @param script Lua source string.
   * @param keys Redis keys passed to script.
   * @param args Additional script arguments.
   * @return Integer result from script or error details.
   */
  RedisResult<std::int64_t> Eval(
      const std::string& script,
      const std::vector<std::string>& keys,
      const std::vector<std::string>& args);

  /**
   * @brief Indicates if client has an active Redis context.
   * @return True when connected, false otherwise.
   */
  [[nodiscard]] bool IsConnected() const;

 private:
  RedisResult<redisReply*> ExecuteCommand(const char* format, ...) const;

  std::string host_;
  int port_;

  // Guards context_ and guarantees command execution happens with a valid connection state.
  mutable std::mutex context_mutex_;
  redisContext* context_{nullptr};
};

}  // namespace ratelimiter
