#include "config_loader.hpp"

#include <fstream>

#include <nlohmann/json.hpp>

namespace ratelimiter {

ConfigResult<GatewayConfig> ConfigLoader::LoadFromFile(const std::string& file_path) const {
  std::ifstream input(file_path);
  if (!input.is_open()) {
    return {ConfigErrorCode::kFileOpenFailed, {}, "Unable to open config file: " + file_path};
  }

  const nlohmann::json root = nlohmann::json::parse(input, nullptr, false);
  if (root.is_discarded()) {
    return {ConfigErrorCode::kParseFailed, {}, "Invalid JSON format"};
  }

  if (!root.contains("tiers") || !root["tiers"].is_array()) {
    return {ConfigErrorCode::kValidationFailed, {}, "Missing or invalid 'tiers' array"};
  }

  GatewayConfig config;
  for (const auto& tier_node : root["tiers"]) {
    if (!tier_node.contains("name") || !tier_node.contains("max_requests") ||
        !tier_node.contains("window_seconds") || !tier_node.contains("burst_limit")) {
      return {ConfigErrorCode::kValidationFailed, {}, "Tier missing required fields"};
    }

    TierRule tier;
    tier.name = tier_node["name"].get<std::string>();
    tier.max_requests = tier_node["max_requests"].get<std::int64_t>();
    tier.window_seconds = tier_node["window_seconds"].get<std::int64_t>();
    tier.burst_limit = tier_node["burst_limit"].get<std::int64_t>();
    config.tiers.push_back(tier);
  }

  if (root.contains("environments") && root["environments"].is_object()) {
    for (auto it = root["environments"].begin(); it != root["environments"].end(); ++it) {
      EnvironmentConfig env_config;
      const auto& env_node = it.value();
      if (env_node.contains("blocked_ip_ranges") && env_node["blocked_ip_ranges"].is_array()) {
        env_config.blocked_ip_ranges = env_node["blocked_ip_ranges"].get<std::vector<std::string>>();
      }
      config.environments.emplace(it.key(), std::move(env_config));
    }
  }

  return {ConfigErrorCode::kOk, std::move(config), {}};
}

}  // namespace ratelimiter
