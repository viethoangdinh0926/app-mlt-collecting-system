#include "otel_tracing.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "opentelemetry/exporters/otlp/otlp_http_exporter_factory.h"
#include "opentelemetry/exporters/otlp/otlp_http_exporter_options.h"
#include "opentelemetry/exporters/otlp/otlp_http_metric_exporter_factory.h"
#include "opentelemetry/exporters/otlp/otlp_http_metric_exporter_options.h"
#include "opentelemetry/metrics/observer_result.h"
#include "opentelemetry/metrics/provider.h"
#include "opentelemetry/sdk/metrics/export/periodic_exporting_metric_reader_factory.h"
#include "opentelemetry/sdk/metrics/meter.h"
#include "opentelemetry/sdk/metrics/meter_provider.h"
#include "opentelemetry/sdk/metrics/meter_provider_factory.h"
#include "opentelemetry/sdk/resource/resource.h"
#include "opentelemetry/sdk/trace/simple_processor_factory.h"
#include "opentelemetry/sdk/trace/tracer_provider.h"
#include "opentelemetry/sdk/trace/tracer_provider_factory.h"
#include "opentelemetry/trace/context.h"
#include "opentelemetry/trace/provider.h"
#include "opentelemetry/trace/scope.h"
#include "opentelemetry/trace/span_metadata.h"

namespace otlp = opentelemetry::exporter::otlp;
namespace resource = opentelemetry::sdk::resource;
namespace trace_api = opentelemetry::trace;
namespace trace_sdk = opentelemetry::sdk::trace;
namespace metrics_api = opentelemetry::metrics;
namespace metrics_sdk = opentelemetry::sdk::metrics;
namespace nostd = opentelemetry::nostd;

namespace otel {
namespace {

std::shared_ptr<trace_sdk::TracerProvider> g_tracer_provider;
std::shared_ptr<metrics_api::MeterProvider> g_meter_provider;
nostd::unique_ptr<metrics_api::Counter<uint64_t>> g_http_requests;
std::vector<nostd::shared_ptr<metrics_api::ObservableInstrument>> g_process_instruments;
std::vector<std::pair<metrics_api::ObservableCallbackPtr, void *>> g_process_callbacks;

std::string EnvOr(const char *key, const char *fallback) {
  const char *value = std::getenv(key);
  return (value && *value) ? std::string(value) : std::string(fallback);
}

nostd::shared_ptr<trace_api::Tracer> GetTracer() {
  auto provider = trace_api::Provider::GetTracerProvider();
  return provider->GetTracer("demo-native-sdk-app", "1.0.0");
}

std::string NormalizeTracesUrl(std::string url) {
  if (url.find("/v1/traces") == std::string::npos) {
    if (!url.empty() && url.back() == '/') {
      url.pop_back();
    }
    url += "/v1/traces";
  }
  return url;
}

std::string NormalizeMetricsUrl(std::string url) {
  if (url.find("/v1/metrics") == std::string::npos) {
    if (!url.empty() && url.back() == '/') {
      url.pop_back();
    }
    url += "/v1/metrics";
  }
  return url;
}

bool ParseKbField(const std::string &line, const char *key, std::uint64_t *out_kb) {
  const std::string prefix = std::string(key) + ":";
  if (line.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  std::istringstream iss(line.substr(prefix.size()));
  std::uint64_t value = 0;
  iss >> value;
  if (!iss) {
    return false;
  }
  *out_kb = value;
  return true;
}

bool ParseU64Field(const std::string &line, const char *key, std::uint64_t *out) {
  const std::string prefix = std::string(key) + ":";
  if (line.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  std::istringstream iss(line.substr(prefix.size()));
  std::uint64_t value = 0;
  iss >> value;
  if (!iss) {
    return false;
  }
  *out = value;
  return true;
}

struct ProcStatus {
  bool ok = false;
  std::uint64_t vm_peak_kb = 0;
  std::uint64_t vm_size_kb = 0;
  std::uint64_t vm_hwm_kb = 0;
  std::uint64_t vm_rss_kb = 0;
  std::uint64_t rss_anon_kb = 0;
  std::uint64_t rss_file_kb = 0;
  std::uint64_t rss_shmem_kb = 0;
  std::uint64_t vm_data_kb = 0;
  std::uint64_t vm_stk_kb = 0;
  std::uint64_t vm_exe_kb = 0;
  std::uint64_t vm_lib_kb = 0;
  std::uint64_t vm_pte_kb = 0;
  std::uint64_t vm_swap_kb = 0;
  std::uint64_t threads = 0;
  std::uint64_t fd_size = 0;
  std::uint64_t voluntary_ctxt_switches = 0;
  std::uint64_t nonvoluntary_ctxt_switches = 0;
};

ProcStatus ReadProcSelfStatus() {
  ProcStatus status;
  std::ifstream in("/proc/self/status");
  if (!in) {
    return status;
  }
  std::string line;
  while (std::getline(in, line)) {
    (void)(ParseKbField(line, "VmPeak", &status.vm_peak_kb) ||
           ParseKbField(line, "VmSize", &status.vm_size_kb) ||
           ParseKbField(line, "VmHWM", &status.vm_hwm_kb) ||
           ParseKbField(line, "VmRSS", &status.vm_rss_kb) ||
           ParseKbField(line, "RssAnon", &status.rss_anon_kb) ||
           ParseKbField(line, "RssFile", &status.rss_file_kb) ||
           ParseKbField(line, "RssShmem", &status.rss_shmem_kb) ||
           ParseKbField(line, "VmData", &status.vm_data_kb) ||
           ParseKbField(line, "VmStk", &status.vm_stk_kb) ||
           ParseKbField(line, "VmExe", &status.vm_exe_kb) ||
           ParseKbField(line, "VmLib", &status.vm_lib_kb) ||
           ParseKbField(line, "VmPTE", &status.vm_pte_kb) ||
           ParseKbField(line, "VmSwap", &status.vm_swap_kb) ||
           ParseU64Field(line, "Threads", &status.threads) ||
           ParseU64Field(line, "FDSize", &status.fd_size) ||
           ParseU64Field(line, "voluntary_ctxt_switches", &status.voluntary_ctxt_switches) ||
           ParseU64Field(line, "nonvoluntary_ctxt_switches", &status.nonvoluntary_ctxt_switches));
  }
  status.ok = true;
  return status;
}

nostd::shared_ptr<metrics_api::ObserverResultT<int64_t>> AsInt64Observer(
    metrics_api::ObserverResult result) {
  if (!nostd::holds_alternative<nostd::shared_ptr<metrics_api::ObserverResultT<int64_t>>>(result)) {
    return nostd::shared_ptr<metrics_api::ObserverResultT<int64_t>>();
  }
  return nostd::get<nostd::shared_ptr<metrics_api::ObserverResultT<int64_t>>>(result);
}

using ProcValueFn = std::uint64_t (*)(const ProcStatus &);

struct ProcGaugeState {
  ProcValueFn value_fn;
  bool as_bytes;
};

void ObserveProcGauge(metrics_api::ObserverResult result, void *state) {
  auto *cfg = static_cast<ProcGaugeState *>(state);
  auto obs = AsInt64Observer(result);
  if (!obs || !cfg) {
    return;
  }
  const ProcStatus st = ReadProcSelfStatus();
  if (!st.ok) {
    return;
  }
  std::uint64_t value = cfg->value_fn(st);
  if (cfg->as_bytes) {
    value *= 1024ULL;
  }
  obs->Observe(static_cast<int64_t>(value));
}

void ObserveProcessUp(metrics_api::ObserverResult result, void *) {
  auto obs = AsInt64Observer(result);
  if (obs) {
    obs->Observe(1);
  }
}

void RecordHttpRequest(const std::string &route, int status_code) {
  if (!g_http_requests) {
    return;
  }
  g_http_requests->Add(1, {
                              {"http.route", route},
                              {"http.response.status_code", std::to_string(status_code)},
                          });
}

void AddProcGauge(metrics_api::Meter &meter, const char *name, const char *help, ProcGaugeState *state,
                  metrics_api::ObservableCallbackPtr cb = ObserveProcGauge) {
  auto instrument = meter.CreateInt64ObservableGauge(name, help);
  instrument->AddCallback(cb, state);
  g_process_instruments.push_back(instrument);
  g_process_callbacks.emplace_back(cb, state);
}

void AddProcCounter(metrics_api::Meter &meter, const char *name, const char *help,
                    ProcGaugeState *state) {
  auto instrument = meter.CreateInt64ObservableCounter(name, help);
  instrument->AddCallback(ObserveProcGauge, state);
  g_process_instruments.push_back(instrument);
  g_process_callbacks.emplace_back(ObserveProcGauge, state);
}

// Stable callback state (must outlive instruments).
ProcGaugeState g_st_rss{[](const ProcStatus &s) { return s.vm_rss_kb; }, true};
ProcGaugeState g_st_vms{[](const ProcStatus &s) { return s.vm_size_kb; }, true};
ProcGaugeState g_st_rss_peak{[](const ProcStatus &s) { return s.vm_hwm_kb; }, true};
ProcGaugeState g_st_vms_peak{[](const ProcStatus &s) { return s.vm_peak_kb; }, true};
ProcGaugeState g_st_rss_anon{[](const ProcStatus &s) { return s.rss_anon_kb; }, true};
ProcGaugeState g_st_rss_file{[](const ProcStatus &s) { return s.rss_file_kb; }, true};
ProcGaugeState g_st_rss_shmem{[](const ProcStatus &s) { return s.rss_shmem_kb; }, true};
ProcGaugeState g_st_vm_data{[](const ProcStatus &s) { return s.vm_data_kb; }, true};
ProcGaugeState g_st_vm_stack{[](const ProcStatus &s) { return s.vm_stk_kb; }, true};
ProcGaugeState g_st_vm_exe{[](const ProcStatus &s) { return s.vm_exe_kb; }, true};
ProcGaugeState g_st_vm_lib{[](const ProcStatus &s) { return s.vm_lib_kb; }, true};
ProcGaugeState g_st_vm_pte{[](const ProcStatus &s) { return s.vm_pte_kb; }, true};
ProcGaugeState g_st_vm_swap{[](const ProcStatus &s) { return s.vm_swap_kb; }, true};
ProcGaugeState g_st_threads{[](const ProcStatus &s) { return s.threads; }, false};
ProcGaugeState g_st_max_fds{[](const ProcStatus &s) { return s.fd_size; }, false};
ProcGaugeState g_st_vol_ctx{[](const ProcStatus &s) { return s.voluntary_ctxt_switches; }, false};
ProcGaugeState g_st_nonvol_ctx{[](const ProcStatus &s) { return s.nonvoluntary_ctxt_switches; },
                               false};

void InitMetrics() {
  std::string url = EnvOr("OTEL_EXPORTER_OTLP_METRICS_ENDPOINT",
                          "http://prometheus:9090/api/v1/otlp/v1/metrics");
  url = NormalizeMetricsUrl(std::move(url));

  int interval_ms = std::atoi(EnvOr("OTEL_METRIC_EXPORT_INTERVAL", "5000").c_str());
  if (interval_ms < 1000) {
    interval_ms = 5000;
  }

  otlp::OtlpHttpMetricExporterOptions opts;
  opts.url = url;
  opts.content_type = otlp::HttpRequestContentType::kBinary;

  auto exporter = otlp::OtlpHttpMetricExporterFactory::Create(opts);
  metrics_sdk::PeriodicExportingMetricReaderOptions reader_opts;
  reader_opts.export_interval_millis = std::chrono::milliseconds(interval_ms);
  reader_opts.export_timeout_millis = std::chrono::milliseconds(3000);
  auto reader =
      metrics_sdk::PeriodicExportingMetricReaderFactory::Create(std::move(exporter), reader_opts);

  auto u_provider = metrics_sdk::MeterProviderFactory::Create();
  auto *sdk_provider = static_cast<metrics_sdk::MeterProvider *>(u_provider.get());
  sdk_provider->AddMetricReader(std::move(reader));
  g_meter_provider = std::shared_ptr<metrics_api::MeterProvider>(std::move(u_provider));
  metrics_api::Provider::SetMeterProvider(g_meter_provider);

  auto meter = g_meter_provider->GetMeter("demo-native-sdk-app", "1.0.0");
  g_http_requests = meter->CreateUInt64Counter(
      "http.server.requests", "Total HTTP requests handled by demo-native-sdk-app");

  // Same metric catalog as the former Prometheus scrape exposition (:8003/metrics).
  auto up = meter->CreateInt64ObservableGauge("process.up",
                                              "Always 1 while the native SDK app is running");
  up->AddCallback(ObserveProcessUp, nullptr);
  g_process_instruments.push_back(up);
  g_process_callbacks.emplace_back(ObserveProcessUp, nullptr);

  AddProcGauge(*meter, "process.resident_memory.bytes",
               "Resident memory size in bytes (VmRSS from /proc/self/status)", &g_st_rss);
  AddProcGauge(*meter, "process.virtual_memory.bytes",
               "Virtual memory size in bytes (VmSize from /proc/self/status)", &g_st_vms);
  AddProcGauge(*meter, "process.resident_memory_peak.bytes",
               "Peak resident memory in bytes (VmHWM from /proc/self/status)", &g_st_rss_peak);
  AddProcGauge(*meter, "process.virtual_memory_peak.bytes",
               "Peak virtual memory in bytes (VmPeak from /proc/self/status)", &g_st_vms_peak);
  AddProcGauge(*meter, "process.rss_anon.bytes", "Anonymous resident memory in bytes (RssAnon)",
               &g_st_rss_anon);
  AddProcGauge(*meter, "process.rss_file.bytes", "File-backed resident memory in bytes (RssFile)",
               &g_st_rss_file);
  AddProcGauge(*meter, "process.rss_shmem.bytes",
               "Shared-memory resident memory in bytes (RssShmem)", &g_st_rss_shmem);
  AddProcGauge(*meter, "process.vm_data.bytes", "Data segment size in bytes (VmData)",
               &g_st_vm_data);
  AddProcGauge(*meter, "process.vm_stack.bytes", "Stack size in bytes (VmStk)", &g_st_vm_stack);
  AddProcGauge(*meter, "process.vm_exe.bytes", "Text/executable segment size in bytes (VmExe)",
               &g_st_vm_exe);
  AddProcGauge(*meter, "process.vm_lib.bytes", "Shared library size in bytes (VmLib)",
               &g_st_vm_lib);
  AddProcGauge(*meter, "process.vm_pte.bytes", "Page table entries size in bytes (VmPTE)",
               &g_st_vm_pte);
  AddProcGauge(*meter, "process.vm_swap.bytes", "Swapped-out memory in bytes (VmSwap)",
               &g_st_vm_swap);
  AddProcGauge(*meter, "process.threads", "Number of threads in the process (Threads)",
               &g_st_threads);
  AddProcGauge(*meter, "process.max_fds", "FDSize from /proc/self/status", &g_st_max_fds);
  AddProcCounter(*meter, "process.voluntary_context_switches",
                 "Voluntary context switches (voluntary_ctxt_switches)", &g_st_vol_ctx);
  AddProcCounter(*meter, "process.nonvoluntary_context_switches",
                 "Nonvoluntary context switches (nonvoluntary_ctxt_switches)", &g_st_nonvol_ctx);

  LogInfo("otel.metrics.otlp initialized endpoint=" + url);
}

void ShutdownMetrics() {
  for (size_t i = 0; i < g_process_instruments.size(); ++i) {
    if (g_process_instruments[i]) {
      g_process_instruments[i]->RemoveCallback(g_process_callbacks[i].first,
                                               g_process_callbacks[i].second);
    }
  }
  g_process_instruments.clear();
  g_process_callbacks.clear();
  if (g_meter_provider) {
    if (auto *sdk = dynamic_cast<metrics_sdk::MeterProvider *>(g_meter_provider.get())) {
      sdk->ForceFlush();
      sdk->Shutdown();
    }
    g_meter_provider.reset();
  }
  nostd::shared_ptr<metrics_api::MeterProvider> noop;
  metrics_api::Provider::SetMeterProvider(noop);
  g_http_requests.reset();
}

}  // namespace

struct ScopedSpan::Impl {
  nostd::shared_ptr<trace_api::Tracer> tracer;
  nostd::shared_ptr<trace_api::Span> span;
  nostd::unique_ptr<trace_api::Scope> scope;
  std::string name;
  int status_code = 0;
};

ScopedSpan::ScopedSpan(const std::string &name) : impl_(new Impl) {
  impl_->name = name;
  impl_->tracer = GetTracer();
  impl_->span = impl_->tracer->StartSpan(name);
  impl_->scope.reset(new trace_api::Scope(impl_->tracer->WithActiveSpan(impl_->span)));
}

ScopedSpan::~ScopedSpan() {
  if (impl_) {
    if (impl_->span) {
      impl_->span->End();
    }
    if (impl_->status_code > 0) {
      RecordHttpRequest(impl_->name, impl_->status_code);
    }
    if (g_tracer_provider) {
      g_tracer_provider->ForceFlush(std::chrono::milliseconds(2000));
    }
    delete impl_;
    impl_ = nullptr;
  }
}

void ScopedSpan::SetAttribute(const std::string &key, const std::string &value) {
  if (impl_ && impl_->span) {
    impl_->span->SetAttribute(key, value);
  }
}

void ScopedSpan::SetAttribute(const std::string &key, std::int64_t value) {
  if (impl_ && impl_->span) {
    impl_->span->SetAttribute(key, value);
  }
}

void ScopedSpan::SetError(const std::string &message) {
  if (impl_ && impl_->span) {
    impl_->span->SetStatus(trace_api::StatusCode::kError, message);
  }
}

void ScopedSpan::SetHttpStatus(int status_code) {
  if (impl_) {
    impl_->status_code = status_code;
  }
  SetAttribute("http.response.status_code", static_cast<std::int64_t>(status_code));
}

std::string CurrentTraceId() {
  auto span = trace_api::GetSpan(opentelemetry::context::RuntimeContext::GetCurrent());
  if (!span || !span->GetContext().IsValid()) {
    return std::string(32, '0');
  }
  char buf[32];
  span->GetContext().trace_id().ToLowerBase16(buf);
  return std::string(buf, 32);
}

std::string CurrentSpanId() {
  auto span = trace_api::GetSpan(opentelemetry::context::RuntimeContext::GetCurrent());
  if (!span || !span->GetContext().IsValid()) {
    return std::string(16, '0');
  }
  char buf[16];
  span->GetContext().span_id().ToLowerBase16(buf);
  return std::string(buf, 16);
}

void LogInfo(const std::string &message) {
  std::cerr << "[trace_id=" << CurrentTraceId() << " span_id=" << CurrentSpanId() << "] "
            << message << std::endl;
}

void Init() {
  std::string url = EnvOr("OTEL_EXPORTER_OTLP_TRACES_ENDPOINT", "");
  if (url.empty()) {
    url = EnvOr("OTEL_EXPORTER_OTLP_ENDPOINT", "http://tempo:4318");
  }
  url = NormalizeTracesUrl(std::move(url));

  otlp::OtlpHttpExporterOptions opts;
  opts.url = url;
  opts.content_type = otlp::HttpRequestContentType::kBinary;

  auto exporter = otlp::OtlpHttpExporterFactory::Create(opts);
  auto processor = trace_sdk::SimpleSpanProcessorFactory::Create(std::move(exporter));

  auto res = resource::Resource::Create({
      {"service.name", EnvOr("OTEL_SERVICE_NAME", "demo-native-sdk-app")},
      {"deployment.environment", "demo"},
      {"telemetry.sdk.language", "cpp"},
      {"native.instrumentation", "in-process-sdk"},
  });

  g_tracer_provider = trace_sdk::TracerProviderFactory::Create(std::move(processor), res);
  trace_api::Provider::SetTracerProvider(
      nostd::shared_ptr<trace_api::TracerProvider>(g_tracer_provider));

  InitMetrics();
  LogInfo("otel.sdk.initialized traces_endpoint=" + url);
}

void Shutdown() {
  ShutdownMetrics();
  if (g_tracer_provider) {
    g_tracer_provider->ForceFlush();
    g_tracer_provider->Shutdown();
    g_tracer_provider.reset();
  }
  nostd::shared_ptr<trace_api::TracerProvider> noop;
  trace_api::Provider::SetTracerProvider(noop);
}

}  // namespace otel
