#!/bin/bash

# --- Python (:8080) ---
curl -s http://localhost:8080/
curl -s http://localhost:8080/api/orders
curl -s http://localhost:8080/api/orders/ord-1001
curl -s -X POST http://localhost:8080/api/checkout -H 'Content-Type: application/json' -d '{"item":"trace-tee","qty":2}'
curl -s http://localhost:8080/api/cascade
curl -s http://localhost:8080/api/error

# --- Java (:8081) ---
curl -s http://localhost:8081/
curl -s http://localhost:8081/api/orders
curl -s http://localhost:8081/api/orders/ord-1001
curl -s -X POST http://localhost:8081/api/checkout -H 'Content-Type: application/json' -d '{"item":"trace-tee","qty":2}'
curl -s http://localhost:8081/api/cascade
curl -s http://localhost:8081/api/error

# --- Native eBPF (:8082) ---
curl -s http://localhost:8082/
curl -s http://localhost:8082/api/orders
curl -s -X POST http://localhost:8082/api/checkout
curl -s http://localhost:8082/api/work
curl -s http://localhost:8082/api/error

# --- Native in-process SDK (:8083) ---
curl -s http://localhost:8083/
curl -s http://localhost:8083/api/orders
curl -s -X POST http://localhost:8083/api/checkout
curl -s http://localhost:8083/api/work
curl -s http://localhost:8083/api/error

echo
echo "Metrics are pushed via OTLP to Prometheus (no /metrics scrape ports)."
echo "Query examples:"
echo "  curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=count by (job) ({__name__=~\".+\"})'"
echo "  curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=jvm_memory_used_bytes'"
echo "  curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=http_server_duration_milliseconds_count'"
echo "  curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=http_server_requests_total'"
echo "  curl -sG 'http://localhost:9090/api/v1/query' --data-urlencode 'query=process_runtime_metric'"
