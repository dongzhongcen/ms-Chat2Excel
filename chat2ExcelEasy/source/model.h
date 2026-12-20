#pragma once

#include <functional>
#include <string>

struct ModelConfig {
    std::string endpoint;
    std::string name;
    std::string key;
};

// writeDelta returns false when the downstream connection has closed.
void streamAnswer(const ModelConfig& config, const std::string& question,
                  const std::string& worksheet, const std::string& rowsJson,
                  const std::function<bool(const std::string&)>& writeDelta,
                  const std::function<bool()>& keepAlive);
