/*
 * Linux native HTTP server.
 * OpenTelemetry details live in otel_tracing.{h,cpp} — this file stays SDK-free.
 */

#include "otel_tracing.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>
#include <string>
#include <thread>

namespace {

constexpr size_t kBufSize = 8192;
volatile sig_atomic_t g_running = 1;

void OnSignal(int) { g_running = 0; }

std::string EnvOr(const char *key, const char *fallback) {
  const char *value = std::getenv(key);
  return (value && *value) ? std::string(value) : std::string(fallback);
}

int SimulateWork(const std::string &label, int min_ms, int max_ms) {
  otel::ScopedSpan span("work." + label);

  static thread_local std::mt19937 rng{std::random_device{}()};
  std::uniform_int_distribution<int> dist(min_ms, max_ms);
  int delay = dist(rng);
  span.SetAttribute("work.label", label);
  span.SetAttribute("work.delay_ms", static_cast<std::int64_t>(delay));
  otel::LogInfo("work.start label=" + label + " delay_ms=" + std::to_string(delay));
  std::this_thread::sleep_for(std::chrono::milliseconds(delay));
  otel::LogInfo("work.done label=" + label + " delay_ms=" + std::to_string(delay));
  return delay;
}

void SendResponse(int client, int status, const char *status_text, const std::string &body) {
  char header[512];
  int header_len = std::snprintf(
      header, sizeof(header),
      "HTTP/1.1 %d %s\r\n"
      "Content-Type: application/json\r\n"
      "Content-Length: %zu\r\n"
      "Connection: close\r\n"
      "\r\n",
      status, status_text, body.size());
  if (header_len > 0) {
    (void)write(client, header, static_cast<size_t>(header_len));
  }
  (void)write(client, body.data(), body.size());
}

std::string RouteName(const char *req) {
  if (std::strncmp(req, "GET / ", 6) == 0 || std::strncmp(req, "GET /HTTP", 9) == 0) {
    return "GET /";
  }
  if (std::strncmp(req, "GET /api/orders", 15) == 0) {
    return "GET /api/orders";
  }
  if (std::strncmp(req, "POST /api/checkout", 18) == 0) {
    return "POST /api/checkout";
  }
  if (std::strncmp(req, "GET /api/work", 13) == 0) {
    return "GET /api/work";
  }
  if (std::strncmp(req, "GET /api/error", 14) == 0) {
    return "GET /api/error";
  }
  return "HTTP unknown";
}

void HandleRequest(int client, const char *req) {
  otel::ScopedSpan span(RouteName(req));
  span.SetAttribute("http.request.method",
                    std::strncmp(req, "POST", 4) == 0 ? "POST" : "GET");

  if (std::strncmp(req, "GET / ", 6) == 0 || std::strncmp(req, "GET /HTTP", 9) == 0) {
    otel::LogInfo("health.check");
    SendResponse(client, 200, "OK",
                 "{\"status\":\"ok\",\"service\":\"demo-native-sdk-app\","
                 "\"instrumentation\":\"in-process-sdk\","
                 "\"message\":\"Hit /api/orders, /api/checkout, or /api/work to generate telemetry\"}");
    span.SetHttpStatus(200);
    return;
  }

  if (std::strncmp(req, "GET /api/orders", 15) == 0) {
    SimulateWork("db.list_orders", 15, 80);
    otel::LogInfo("orders.list");
    SendResponse(client, 200, "OK",
                 "{\"orders\":["
                 "{\"id\":\"ord-1001\",\"item\":\"observability-mug\",\"status\":\"shipped\"},"
                 "{\"id\":\"ord-1002\",\"item\":\"trace-tee\",\"status\":\"processing\"},"
                 "{\"id\":\"ord-1003\",\"item\":\"span-sticker-pack\",\"status\":\"pending\"}"
                 "]}");
    span.SetHttpStatus(200);
    return;
  }

  if (std::strncmp(req, "POST /api/checkout", 18) == 0) {
    otel::LogInfo("checkout.start");
    SimulateWork("checkout.validate", 20, 70);
    SimulateWork("checkout.payment", 40, 180);
    if ((std::rand() % 100) < 15) {
      otel::LogInfo("checkout.payment_failed");
      span.SetError("payment declined");
      span.SetHttpStatus(402);
      SendResponse(client, 402, "Payment Required", "{\"error\":\"payment declined\"}");
      return;
    }
    SimulateWork("checkout.fulfill", 25, 100);
    otel::LogInfo("checkout.success");
    SendResponse(client, 201, "Created",
                 "{\"id\":\"ord-native-sdk\",\"item\":\"native-widget\",\"qty\":1,\"status\":\"confirmed\"}");
    span.SetHttpStatus(201);
    return;
  }

  if (std::strncmp(req, "GET /api/work", 13) == 0) {
    otel::LogInfo("work.endpoint");
    SimulateWork("cpu.burst", 50, 200);
    SendResponse(client, 200, "OK", "{\"message\":\"native sdk work complete\"}");
    span.SetHttpStatus(200);
    return;
  }

  if (std::strncmp(req, "GET /api/error", 14) == 0) {
    otel::LogInfo("intentional.error");
    span.SetError("intentional failure");
    span.SetHttpStatus(500);
    SendResponse(client, 500, "Internal Server Error",
                 "{\"error\":\"intentional failure for trace/error demos\"}");
    return;
  }

  span.SetHttpStatus(404);
  SendResponse(client, 404, "Not Found", "{\"error\":\"not found\"}");
}

}  // namespace

int main() {
  const int port = std::atoi(EnvOr("APP_PORT", "8083").c_str());

  std::srand(static_cast<unsigned>(std::time(nullptr)) ^ static_cast<unsigned>(getpid()));
  signal(SIGINT, OnSignal);
  signal(SIGTERM, OnSignal);

  otel::Init();

  int server_fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) {
    perror("socket");
    return 1;
  }

  int yes = 1;
  setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(static_cast<uint16_t>(port > 0 ? port : 8083));

  if (bind(server_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    perror("bind");
    close(server_fd);
    return 1;
  }
  if (listen(server_fd, 64) < 0) {
    perror("listen");
    close(server_fd);
    return 1;
  }

  otel::LogInfo("demo-native-sdk-app listening on port " +
                std::to_string(port > 0 ? port : 8083));

  while (g_running) {
    sockaddr_in client_addr{};
    socklen_t client_len = sizeof(client_addr);
    int client = accept(server_fd, reinterpret_cast<sockaddr *>(&client_addr), &client_len);
    if (client < 0) {
      if (!g_running) {
        break;
      }
      perror("accept");
      continue;
    }

    char buf[kBufSize];
    ssize_t n = read(client, buf, sizeof(buf) - 1);
    if (n > 0) {
      buf[n] = '\0';
      HandleRequest(client, buf);
    }
    close(client);
  }

  close(server_fd);
  otel::Shutdown();
  return 0;
}
