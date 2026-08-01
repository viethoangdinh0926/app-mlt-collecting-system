#pragma once

#include <cstdint>
#include <string>

// Thin facade over OpenTelemetry C++ so server logic stays SDK-free.
namespace otel {

void Init();
void Shutdown();

std::string CurrentTraceId();
std::string CurrentSpanId();
void LogInfo(const std::string &message);

// RAII span; implementation details live in otel_tracing.cpp.
class ScopedSpan {
 public:
  explicit ScopedSpan(const std::string &name);
  ~ScopedSpan();

  ScopedSpan(const ScopedSpan &) = delete;
  ScopedSpan &operator=(const ScopedSpan &) = delete;

  void SetAttribute(const std::string &key, const std::string &value);
  void SetAttribute(const std::string &key, std::int64_t value);
  void SetError(const std::string &message);
  void SetHttpStatus(int status_code);

 private:
  struct Impl;
  Impl *impl_;
};

}  // namespace otel
