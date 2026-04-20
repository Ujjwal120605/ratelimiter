#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ratelimiter {

enum class ConfigErrorCode : std::uint8_t {
  kOk = 0,
  kFileOpenFailed,
  kParseFailed,
  kValidationFailed
};

template <typename T>
struct ConfigResult {
  ConfigErrorCode code{ConfigErrorCode::kOk};
  T value{};
  std::string message{};

  [[nodiscard]] bool ok() const { return code == ConfigErrorCode::kOk; }
};

template <>
struct ConfigResult<void> {
  ConfigErrorCode code{ConfigErrorCode::kOk};
  std::string message{};

  [[nodiscard]] bool ok() const { return code == ConfigErrorCode::kOk; }
};

struct TierRule {
  std::string name{};
  std::int64_t max_requests{0};
  std::int64_t window_seconds{0};
  std::int64_t burst_limit{0};
};

struct EnvironmentConfig {
  std::vector<std::string> blocked_ip_ranges{};
};

struct GatewayConfig {
  std::vector<TierRule> tiers{};
  std::unordered_map<std::string, EnvironmentConfig> environments{};
};

class ConfigLoader {
 public:
  /**
   * @brief Load gateway configuration from JSON file.
   * @param file_path Absolute or relative JSON config path.
   * @return Parsed GatewayConfig or error details.
   */
  ConfigResult<GatewayConfig> LoadFromFile(const std::string& file_path) const;
};

}  // namespace ratelimiter
