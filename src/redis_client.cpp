#include "redis_client.hpp"

#include <cstdarg>
#include <cstdio>
#include <memory>
#include <utility>

#include <hiredis/hiredis.h>

namespace ratelimiter {

namespace {
constexpr int kDefaultConnectTimeoutMs = 2000;
constexpr int kDefaultSocketTimeoutMs = 2000;
}  // namespace

RedisClient::RedisClient(std::string host, int port) : host_(std::move(host)), port_(port) {}

RedisClient::~RedisClient() { static_cast<void>(Disconnect()); }

RedisResult<void> RedisClient::Connect() {
  std::lock_guard<std::mutex> lock(context_mutex_);
  if (context_ != nullptr) {
    return {};
  }

  const timeval connect_timeout{
      .tv_sec = kDefaultConnectTimeoutMs / 1000,
      .tv_usec = (kDefaultConnectTimeoutMs % 1000) * 1000};

  redisContext* new_context = redisConnectWithTimeout(host_.c_str(), port_, connect_timeout);
  if (new_context == nullptr) {
    return {RedisErrorCode::kAllocationFailed, "redisConnectWithTimeout returned null"};
  }

  if (new_context->err != 0) {
    std::string error_message = new_context->errstr;
    redisFree(new_context);
    return {RedisErrorCode::kConnectionFailed, error_message};
  }

  const timeval socket_timeout{
      .tv_sec = kDefaultSocketTimeoutMs / 1000,
      .tv_usec = (kDefaultSocketTimeoutMs % 1000) * 1000};
  redisSetTimeout(new_context, socket_timeout);

  context_ = new_context;
  return {};
}

RedisResult<void> RedisClient::Disconnect() {
  std::lock_guard<std::mutex> lock(context_mutex_);
  if (context_ != nullptr) {
    redisFree(context_);
    context_ = nullptr;
  }
  return {};
}

RedisResult<void> RedisClient::Reconnect() {
  {
    std::lock_guard<std::mutex> lock(context_mutex_);
    if (context_ != nullptr) {
      redisFree(context_);
      context_ = nullptr;
    }
  }
  return Connect();
}

RedisResult<void> RedisClient::ZAdd(const std::string& key,
                                    double score,
                                    const std::string& member) {
  RedisResult<redisReply*> cmd_result =
      ExecuteCommand("ZADD %s %.17g %s", key.c_str(), score, member.c_str());
  if (!cmd_result.ok()) {
    return {cmd_result.code, cmd_result.message};
  }

  std::unique_ptr<redisReply, decltype(&freeReplyObject)> reply(cmd_result.value, freeReplyObject);
  if (reply->type == REDIS_REPLY_ERROR) {
    return {RedisErrorCode::kCommandFailed, reply->str != nullptr ? reply->str : "ZADD failed"};
  }
  return {};
}

RedisResult<std::vector<std::string>> RedisClient::ZRangeByScore(const std::string& key,
                                                                 const std::string& min_score,
                                                                 const std::string& max_score) {
  RedisResult<redisReply*> cmd_result = ExecuteCommand(
      "ZRANGEBYSCORE %s %s %s", key.c_str(), min_score.c_str(), max_score.c_str());
  if (!cmd_result.ok()) {
    return {cmd_result.code, {}, cmd_result.message};
  }

  std::unique_ptr<redisReply, decltype(&freeReplyObject)> reply(cmd_result.value, freeReplyObject);
  if (reply->type == REDIS_REPLY_ERROR) {
    return {RedisErrorCode::kCommandFailed, {}, reply->str != nullptr ? reply->str : "ZRANGEBYSCORE failed"};
  }
  if (reply->type != REDIS_REPLY_ARRAY) {
    return {RedisErrorCode::kReplyTypeMismatch, {}, "ZRANGEBYSCORE expected array reply"};
  }

  std::vector<std::string> members;
  members.reserve(reply->elements);
  for (size_t i = 0; i < reply->elements; ++i) {
    const redisReply* elem = reply->element[i];
    if (elem == nullptr || elem->str == nullptr) {
      continue;
    }
    members.emplace_back(elem->str, static_cast<size_t>(elem->len));
  }
  return {RedisErrorCode::kOk, std::move(members), {}};
}

RedisResult<std::string> RedisClient::HGet(const std::string& key, const std::string& field) {
  RedisResult<redisReply*> cmd_result =
      ExecuteCommand("HGET %s %s", key.c_str(), field.c_str());
  if (!cmd_result.ok()) {
    return {cmd_result.code, {}, cmd_result.message};
  }

  std::unique_ptr<redisReply, decltype(&freeReplyObject)> reply(cmd_result.value, freeReplyObject);
  if (reply->type == REDIS_REPLY_NIL) {
    return {RedisErrorCode::kOk, "", {}};
  }
  if (reply->type == REDIS_REPLY_ERROR) {
    return {RedisErrorCode::kCommandFailed, {}, reply->str != nullptr ? reply->str : "HGET failed"};
  }
  if (reply->type != REDIS_REPLY_STRING) {
    return {RedisErrorCode::kReplyTypeMismatch, {}, "HGET expected string reply"};
  }
  return {RedisErrorCode::kOk, std::string(reply->str, static_cast<size_t>(reply->len)), {}};
}

RedisResult<void> RedisClient::HSet(const std::string& key,
                                    const std::string& field,
                                    const std::string& value) {
  RedisResult<redisReply*> cmd_result =
      ExecuteCommand("HSET %s %s %s", key.c_str(), field.c_str(), value.c_str());
  if (!cmd_result.ok()) {
    return {cmd_result.code, cmd_result.message};
  }

  std::unique_ptr<redisReply, decltype(&freeReplyObject)> reply(cmd_result.value, freeReplyObject);
  if (reply->type == REDIS_REPLY_ERROR) {
    return {RedisErrorCode::kCommandFailed, reply->str != nullptr ? reply->str : "HSET failed"};
  }
  return {};
}

RedisResult<void> RedisClient::Expire(const std::string& key, std::int64_t ttl_seconds) {
  RedisResult<redisReply*> cmd_result =
      ExecuteCommand("EXPIRE %s %lld", key.c_str(), static_cast<long long>(ttl_seconds));
  if (!cmd_result.ok()) {
    return {cmd_result.code, cmd_result.message};
  }

  std::unique_ptr<redisReply, decltype(&freeReplyObject)> reply(cmd_result.value, freeReplyObject);
  if (reply->type == REDIS_REPLY_ERROR) {
    return {RedisErrorCode::kCommandFailed, reply->str != nullptr ? reply->str : "EXPIRE failed"};
  }
  return {};
}

RedisResult<std::int64_t> RedisClient::Eval(const std::string& script,
                                            const std::vector<std::string>& keys,
                                            const std::vector<std::string>& args) {
  std::string command = "EVAL " + script + " " + std::to_string(keys.size());
  for (const std::string& key : keys) {
    command.append(" ").append(key);
  }
  for (const std::string& arg : args) {
    command.append(" ").append(arg);
  }

  RedisResult<redisReply*> cmd_result = ExecuteCommand("%s", command.c_str());
  if (!cmd_result.ok()) {
    return {cmd_result.code, 0, cmd_result.message};
  }

  std::unique_ptr<redisReply, decltype(&freeReplyObject)> reply(cmd_result.value, freeReplyObject);
  if (reply->type == REDIS_REPLY_ERROR) {
    return {RedisErrorCode::kCommandFailed, 0, reply->str != nullptr ? reply->str : "EVAL failed"};
  }
  if (reply->type != REDIS_REPLY_INTEGER) {
    return {RedisErrorCode::kReplyTypeMismatch, 0, "EVAL expected integer reply"};
  }
  return {RedisErrorCode::kOk, reply->integer, {}};
}

bool RedisClient::IsConnected() const {
  std::lock_guard<std::mutex> lock(context_mutex_);
  return context_ != nullptr;
}

RedisResult<redisReply*> RedisClient::ExecuteCommand(const char* format, ...) const {
  std::lock_guard<std::mutex> lock(context_mutex_);
  if (context_ == nullptr) {
    return {RedisErrorCode::kNotConnected, nullptr, "Redis context is not connected"};
  }

  va_list args;
  va_start(args, format);
  redisReply* reply =
      static_cast<redisReply*>(redisvCommand(context_, format, args));
  va_end(args);

  if (reply == nullptr) {
    const std::string error = context_->errstr != nullptr ? context_->errstr : "null reply";
    return {RedisErrorCode::kNullReply, nullptr, error};
  }
  return {RedisErrorCode::kOk, reply, {}};
}

}  // namespace ratelimiter
