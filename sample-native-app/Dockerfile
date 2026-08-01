FROM debian:bookworm-slim AS build

RUN apt-get update \
    && apt-get install -y --no-install-recommends gcc libc6-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY server.c .
# Uninstrumented Linux native binary — telemetry comes from the OBI eBPF sidecar
RUN gcc -O2 -Wall -Wextra -o demo-native-app server.c

FROM debian:bookworm-slim

WORKDIR /app
COPY --from=build /src/demo-native-app /app/demo-native-app

ENV APP_PORT=8082 \
    OTEL_SERVICE_NAME=demo-native-app \
    OTEL_RESOURCE_ATTRIBUTES=service.name=demo-native-app,deployment.environment=demo

EXPOSE 8082

# Approach A: out-of-process auto-agent (OBI / otel/ebpf-instrument)
CMD ["/app/demo-native-app"]
