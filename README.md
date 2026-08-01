# Open Observability Stack

A local Docker Compose demo of **application observability** with Grafana, Prometheus, Loki, and Tempo. Four sample apps (Python, Java, and two native variants) show different OpenTelemetry instrumentation styles — auto-agents, eBPF, and an in-process C++ SDK.

## Architecture

```text
┌──────────────────────────────────────────────────────────────────────────┐
│                         Sample applications                              │
│  Python :8080   Java :8081   Native(eBPF) :8082   Native(SDK) :8083     │
└─────────┬───────────────┬──────────────────┬──────────────────┬──────────┘
          │               │                  │                  │
          │ OTLP          │ OTLP             │ eBPF (OBI)       │ OTLP HTTP
          │ + /metrics    │ + /metrics       │ + /metrics       │ + /metrics
          ▼               ▼                  ▼                  ▼
     ┌─────────┐    ┌─────────┐         ┌─────────┐       ┌─────────┐
     │ Tempo   │◄───│ Tempo   │◄────────│  OBI    │───────►│ Tempo   │
     │ traces  │    │         │         │         │        │         │
     └────▲────┘    └─────────┘         └────┬────┘        └─────────┘
          │                                   │
          │                              Prometheus
          │                              scrapes :800x
     ┌────┴────┐                         ┌────▼────┐
     │ Alloy   │── pushes logs ─────────►│  Loki   │
     │(Docker  │                         │  logs   │
     │  logs)  │                         └────┬────┘
     └─────────┘                              │
                                         ┌────▼────┐
                                         │ Grafana │ :3333
                                         │ Explore │
                                         └─────────┘
```

| Signal   | Backend     | How it gets there                                      |
|----------|-------------|--------------------------------------------------------|
| Traces   | Tempo       | OTLP (apps / OBI) → `:4317` gRPC or `:4318` HTTP       |
| Metrics  | Prometheus  | Agents/SDKs **push** OTLP to `http://prometheus:9090/api/v1/otlp/v1/metrics` |
| Logs     | Loki        | Alloy tails Docker stdout/stderr and pushes to Loki    |
| UI       | Grafana     | Provisioned datasources for Prometheus, Loki, Tempo    |

## Sample applications

| App | Port | Service name | Instrumentation |
|-----|------|--------------|-----------------|
| Python Flask | `8080` | `demo-python-app` | `uv sync` → `sitecustomize` (OTel + process metrics) |
| Java HTTP | `8081` | `demo-java-app` | Java agent via `JAVA_TOOL_OPTIONS=-javaagent:...` |
| Native C (no SDK) | `8082` | `demo-native-app` | **Out-of-process** OBI eBPF (`otel/ebpf-instrument`) |
| Native C++ (SDK) | `8083` | `demo-native-sdk-app` | **In-process** OpenTelemetry C++ SDK |

Shared demo endpoints (where supported):

- `GET /` — health
- `GET /api/orders` — list orders
- `POST /api/checkout` — checkout (occasional payment errors)
- `GET /api/cascade` — nested HTTP calls (Python / Java)
- `GET /api/work` — CPU-ish work (native apps)
- `GET /api/error` — intentional failure for error traces

## Prerequisites

- Docker and Docker Compose
- Privileged containers allowed (required for OBI eBPF)
- Linux host recommended for the eBPF native demo

## Quick start

### 1. Build native SDK dependencies and export files (first time)

Dependency images write install trees into `sample-native-app-sdk/artifacts/`; the runtime image copies those directories/files (not other images):

```bash
# 1) Build OTel C++ SDK image, export → artifacts/otel/
docker-compose --profile build-sdk build otel-cpp-sdk
(cd sample-native-app-sdk && ./export-artifacts.sh otel)

# 2) Compile app against artifacts/otel, export → artifacts/bin/
docker-compose --profile build-app build native-sdk-app-build
(cd sample-native-app-sdk && ./export-artifacts.sh app)
```

### 2. Start the stack

```bash
docker-compose up -d --build
```

If Compose fails recreating an old container with `KeyError: 'ContainerConfig'` (Compose 1.x + newer Docker), remove the stale container and retry:

```bash
docker rm -f sample-otel-app sample-otel-java-app sample-otel-native-app sample-otel-native-sdk-app
docker-compose up -d --build
```

### 3. Generate traffic

```bash
./test.sh
# or individual curls — see “Testing” below
```

### 4. Open Grafana

- UI: [http://localhost:3333](http://localhost:3333) — login `admin` / `admin`
- Explore → **Tempo**: search `demo-python-app`, `demo-java-app`, `demo-native-app`, `demo-native-sdk-app`
- Explore → **Loki**: `{job="sample-apps"}` or `{service="demo-python-app"}`
- Explore → **Prometheus**: e.g. `process_resident_memory_bytes`, `jvm_memory_used_bytes`, `http_server_requests_total`

Python logs include `trace_id=…` for Loki → Tempo links. Native SDK logs do as well.

## Ports

| Port | Service |
|------|---------|
| 3333 | Grafana |
| 9090 | Prometheus |
| 3100 | Loki |
| 3200 | Tempo HTTP/API |
| 4317 | Tempo OTLP gRPC |
| 4318 | Tempo OTLP HTTP |
| 12345 | Alloy UI/API |
| 8080 | Python app (metrics pushed via OTLP) |
| 8081 | Java app (metrics pushed via OTLP) |
| 8082 | Native eBPF app (OBI pushes metrics via OTLP) |
| 8083 | Native SDK app (metrics pushed via OTLP) |

## Project layout

```text
.
├── docker-compose.yml
├── prometheus.yml
├── loki.yml
├── tempo.yml
├── alloy/config.alloy
├── grafana/provisioning/datasources/
├── sample-app/                 # Python + OTel auto-instrumentation
├── sample-java-app/            # Java + OTel Java agent
├── sample-native-app/          # Plain C binary (OBI/eBPF)
├── sample-native-app-sdk/      # C++ binary + in-process OTel SDK
│   ├── Dockerfile.otel-sdk     # build OTel C++ SDK image
│   ├── Dockerfile.app-build    # compile app
│   ├── Dockerfile              # runtime image
│   ├── server.cpp
│   ├── otel_tracing.h / .cpp   # OTel + Prometheus /metrics
│   └── CMakeLists.txt
└── test.sh
```

### Native SDK build → export → runtime COPY

| Step | Dockerfile / script | Output |
|------|---------------------|--------|
| Build SDK | `Dockerfile.otel-sdk` → image `otel-cpp-sdk:v1.18.0` | image with `/opt/otel` |
| Export SDK | `./export-artifacts.sh otel` | `artifacts/otel/{lib,include,...}` |
| Build app | `Dockerfile.app-build` (`COPY artifacts/otel`) | image with `/out/demo-native-sdk-app` |
| Export app | `./export-artifacts.sh app` | `artifacts/bin/demo-native-sdk-app` |
| Runtime | `Dockerfile` (`COPY artifacts/...`) | runnable image |

Rebuild after changes:

```bash
# SDK changed
docker-compose --profile build-sdk build otel-cpp-sdk
(cd sample-native-app-sdk && ./export-artifacts.sh otel)

# App code changed (needs artifacts/otel present)
docker-compose --profile build-app build native-sdk-app-build
(cd sample-native-app-sdk && ./export-artifacts.sh app)

docker-compose build native-sdk-app && docker-compose up -d native-sdk-app
```

## Testing

```bash
./test.sh
```

Examples:

```bash
# Python
curl -s http://localhost:8080/api/cascade

# Java
curl -s http://localhost:8081/api/cascade

# Native eBPF
curl -s http://localhost:8082/api/work

# Native in-process SDK
curl -s http://localhost:8083/api/work

# Confirm OTLP-pushed metrics in Prometheus
curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=count by (job) ({__name__=~".+"})'
curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=jvm_memory_used_bytes'
curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=http_server_requests_total'
```

## Metrics notes

Metrics are **pushed** with OTLP/HTTP to Prometheus (`--web.enable-otlp-receiver`). Prometheus does not scrape the apps.

- **Python**: HTTP server/client metrics plus scrape-parity process/GC metrics (`process_resident_memory_bytes`, `python_gc_*`, …)
- **Java**: Same JVM + HTTP catalog as the old `:8001/metrics` scrape (classic histogram buckets)
- **Native eBPF (OBI)**: Same application HTTP RED/body-size histograms as the old `:8002/metrics` scrape
- **Native SDK**: `http_server_requests_total` plus the full `/proc/self/status` process catalog from the old `:8003/metrics` scrape

Signal-specific endpoints (traces ≠ metrics). Use the **full** metrics path — OTel does not append `/v1/metrics` when `OTEL_EXPORTER_OTLP_METRICS_ENDPOINT` is set:

```text
OTEL_EXPORTER_OTLP_TRACES_ENDPOINT=http://tempo:4317   # or :4318/v1/traces
OTEL_EXPORTER_OTLP_METRICS_ENDPOINT=http://prometheus:9090/api/v1/otlp/v1/metrics
```

## Why Alloy?

Apps log to stdout/stderr. Loki does not scrape Docker logs by itself. **Grafana Alloy** discovers the sample containers, tails their logs, and pushes them to Loki. Traces and metrics work without Alloy; centralized logs do not.

## Data retention

Stopping an app does **not** immediately delete its history. Grafana queries Prometheus, Tempo, and Loki, which keep already-ingested data until backend retention or volume cleanup. Recreating containers / removing volumes can wipe local storage used by this demo.

## Tear down

```bash
docker-compose down
# also remove Grafana volume (and any other named volumes):
docker-compose down -v
```
