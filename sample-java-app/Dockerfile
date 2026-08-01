FROM eclipse-temurin:21-jdk-jammy AS build

WORKDIR /src
COPY src/DemoApp.java .
RUN javac DemoApp.java && jar cfe demo-java-app.jar DemoApp DemoApp.class

FROM eclipse-temurin:21-jre-jammy

WORKDIR /app

# OpenTelemetry Java auto-agent
ADD https://github.com/open-telemetry/opentelemetry-java-instrumentation/releases/download/v2.15.0/opentelemetry-javaagent.jar \
    /otel/opentelemetry-javaagent.jar

COPY --from=build /src/demo-java-app.jar /app/demo-java-app.jar

ENV APP_PORT=8081 \
    APP_BASE_URL=http://127.0.0.1:8081 \
    OTEL_SERVICE_NAME=demo-java-app \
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
    # Inject Java auto-agent without making application code changes
    JAVA_TOOL_OPTIONS="-javaagent:/otel/opentelemetry-javaagent.jar"

EXPOSE 8081

CMD ["java", "-jar", "/app/demo-java-app.jar"]
