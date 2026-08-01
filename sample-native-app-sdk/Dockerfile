# Runtime image — copies files exported to ./artifacts (not from other images).
#
# Prerequisites:
#   docker-compose --profile build-sdk build otel-cpp-sdk
#   ./export-artifacts.sh otel
#   docker-compose --profile build-app build native-sdk-app-build
#   ./export-artifacts.sh app
#
# Then:
#   docker-compose build native-sdk-app
#   docker-compose up -d native-sdk-app

FROM debian:bookworm-slim

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    libcurl4 \
    libprotobuf32 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

COPY artifacts/bin/demo-native-sdk-app /app/demo-native-sdk-app
COPY artifacts/otel/lib /opt/otel/lib

ENV LD_LIBRARY_PATH=/opt/otel/lib \
    APP_PORT=8083 \
    OTEL_SERVICE_NAME=demo-native-sdk-app \
    OTEL_RESOURCE_ATTRIBUTES=service.name=demo-native-sdk-app,deployment.environment=demo \
    OTEL_EXPORTER_OTLP_TRACES_ENDPOINT=http://tempo:4318/v1/traces \
    OTEL_EXPORTER_OTLP_METRICS_ENDPOINT=http://prometheus:9090/api/v1/otlp/v1/metrics \
    OTEL_EXPORTER_OTLP_PROTOCOL=http/protobuf \
    OTEL_METRIC_EXPORT_INTERVAL=5000

EXPOSE 8083

CMD ["/app/demo-native-sdk-app"]
