"""
Demo Flask app for application-only observability.

No manual OpenTelemetry SDK wiring — instrumentation and process metrics
are loaded via sitecustomize (installed with uv sync) before this module runs.
"""

from __future__ import annotations

import logging
import os
import random
import time
from typing import Any

import requests
from flask import Flask, jsonify, request

app = Flask(__name__)


class _OTelLogDefaults(logging.Filter):
    """Ensure format keys exist even before a request span is active."""

    def filter(self, record: logging.LogRecord) -> bool:
        if not hasattr(record, "otelTraceID"):
            record.otelTraceID = "0" * 32  # type: ignore[attr-defined]
        if not hasattr(record, "otelSpanID"):
            record.otelSpanID = "0" * 16  # type: ignore[attr-defined]
        return True


logging.basicConfig(
    level=logging.INFO,
    # otelTraceID / otelSpanID are injected by the OTel logging auto-instrumentation
    format="%(asctime)s %(levelname)s [trace_id=%(otelTraceID)s span_id=%(otelSpanID)s] [%(name)s] %(message)s",
)
logging.getLogger().addFilter(_OTelLogDefaults())
logger = logging.getLogger("demo-python-app")

ORDERS: dict[str, dict[str, Any]] = {
    "ord-1001": {"id": "ord-1001", "item": "observability-mug", "qty": 2, "status": "shipped"},
    "ord-1002": {"id": "ord-1002", "item": "trace-tee", "qty": 1, "status": "processing"},
    "ord-1003": {"id": "ord-1003", "item": "span-sticker-pack", "qty": 5, "status": "pending"},
}

BASE_URL = os.getenv("APP_BASE_URL", "http://127.0.0.1:8080")


def _simulate_work(label: str, min_ms: int = 20, max_ms: int = 120) -> int:
    delay_ms = random.randint(min_ms, max_ms)
    logger.info("work.start label=%s delay_ms=%s", label, delay_ms)
    time.sleep(delay_ms / 1000.0)
    logger.info("work.done label=%s delay_ms=%s", label, delay_ms)
    return delay_ms


@app.get("/")
def health() -> Any:
    logger.info("health.check")
    return jsonify(
        {
            "status": "ok",
            "service": os.getenv("OTEL_SERVICE_NAME", "demo-python-app"),
            "message": "Hit /api/orders, /api/checkout, or /api/cascade to generate telemetry",
        }
    )


@app.get("/api/orders")
def list_orders() -> Any:
    _simulate_work("db.list_orders", 15, 80)
    logger.info("orders.list count=%s", len(ORDERS))
    return jsonify({"orders": list(ORDERS.values())})


@app.get("/api/orders/<order_id>")
def get_order(order_id: str) -> Any:
    _simulate_work("db.get_order", 10, 60)
    order = ORDERS.get(order_id)
    if order is None:
        logger.warning("orders.not_found order_id=%s", order_id)
        return jsonify({"error": "order not found", "order_id": order_id}), 404

    logger.info("orders.get order_id=%s status=%s", order_id, order["status"])
    return jsonify(order)


@app.post("/api/checkout")
def checkout() -> Any:
    payload = request.get_json(silent=True) or {}
    item = payload.get("item", "mystery-sku")
    qty = int(payload.get("qty", 1))

    logger.info("checkout.start item=%s qty=%s", item, qty)
    _simulate_work("checkout.validate", 20, 70)
    _simulate_work("checkout.payment", 40, 180)

    # Occasionally fail so Tempo/Grafana show error spans.
    if random.random() < 0.15:
        logger.error("checkout.payment_failed item=%s qty=%s", item, qty)
        return jsonify({"error": "payment declined", "item": item, "qty": qty}), 402

    order_id = f"ord-{random.randint(2000, 9999)}"
    order = {"id": order_id, "item": item, "qty": qty, "status": "confirmed"}
    ORDERS[order_id] = order

    _simulate_work("checkout.fulfill", 25, 100)
    logger.info("checkout.success order_id=%s", order_id)
    return jsonify(order), 201


@app.get("/api/cascade")
def cascade() -> Any:
    """Call sibling endpoints so auto-instrumented HTTP clients create child spans."""
    logger.info("cascade.start")
    _simulate_work("cascade.prepare", 10, 40)

    orders_resp = requests.get(f"{BASE_URL}/api/orders", timeout=5)
    orders_resp.raise_for_status()
    orders = orders_resp.json().get("orders", [])

    if not orders:
        return jsonify({"error": "no orders available"}), 404

    sample = random.choice(orders)
    detail_resp = requests.get(f"{BASE_URL}/api/orders/{sample['id']}", timeout=5)
    detail_resp.raise_for_status()

    logger.info("cascade.done order_id=%s", sample["id"])
    return jsonify(
        {
            "message": "cascade complete",
            "listed": len(orders),
            "selected": detail_resp.json(),
        }
    )


@app.get("/api/error")
def boom() -> Any:
    logger.error("intentional.error")
    raise RuntimeError("intentional failure for trace/error demos")


if __name__ == "__main__":
    port = int(os.getenv("APP_PORT", "8080"))
    app.run(host="0.0.0.0", port=port)
