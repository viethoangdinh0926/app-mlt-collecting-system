FROM python:3.12-slim

COPY --from=ghcr.io/astral-sh/uv:latest /uv /uvx /bin/

WORKDIR /app

# Project + lockfile; uv creates .venv and installs this package (incl. sitecustomize).
COPY pyproject.toml uv.lock sitecustomize.py app.py ./
RUN uv sync --frozen --no-dev

ENV PATH="/app/.venv/bin:$PATH" \
    APP_PORT=8080 \
    APP_BASE_URL=http://127.0.0.1:8080 \
    OTEL_SERVICE_NAME=demo-python-app \
    OTEL_TRACES_EXPORTER=otlp \
    OTEL_METRICS_EXPORTER=otlp \
    OTEL_LOGS_EXPORTER=none \
    # Traces → Tempo (gRPC)
    OTEL_EXPORTER_OTLP_TRACES_ENDPOINT=http://tempo:4317 \
    OTEL_EXPORTER_OTLP_TRACES_PROTOCOL=grpc \
    # Metrics → Prometheus OTLP receiver (full path; signal-specific endpoints are not rewritten)
    OTEL_EXPORTER_OTLP_METRICS_ENDPOINT=http://prometheus:9090/api/v1/otlp/v1/metrics \
    OTEL_EXPORTER_OTLP_METRICS_PROTOCOL=http/protobuf \
    # Classic buckets so Prometheus stores _bucket/_sum/_count like scrape mode
    OTEL_EXPORTER_OTLP_METRICS_DEFAULT_HISTOGRAM_AGGREGATION=explicit_bucket_histogram \
    OTEL_METRIC_EXPORT_INTERVAL=5000 \
    OTEL_PYTHON_LOGGING_AUTO_INSTRUMENTATION_ENABLED=true

EXPOSE 8080

# sitecustomize (installed via uv sync) loads OTel auto-instrumentation + process metrics
CMD ["python", "app.py"]
