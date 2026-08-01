import com.sun.net.httpserver.HttpExchange;
import com.sun.net.httpserver.HttpServer;

import java.io.IOException;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadLocalRandom;
import java.util.logging.Logger;

/**
 * Demo Java HTTP app for application-only observability.
 *
 * No OpenTelemetry SDK imports — instrumentation comes from the
 * OpenTelemetry Java agent injected via JAVA_TOOL_OPTIONS.
 */
public final class DemoApp {
    private static final Logger LOG = Logger.getLogger("demo-java-app");
    private static final Map<String, String> ORDERS = new ConcurrentHashMap<>();

    static {
        ORDERS.put("ord-1001", "{\"id\":\"ord-1001\",\"item\":\"observability-mug\",\"status\":\"shipped\"}");
        ORDERS.put("ord-1002", "{\"id\":\"ord-1002\",\"item\":\"trace-tee\",\"status\":\"processing\"}");
        ORDERS.put("ord-1003", "{\"id\":\"ord-1003\",\"item\":\"span-sticker-pack\",\"status\":\"pending\"}");
    }

    public static void main(String[] args) throws Exception {
        int port = Integer.parseInt(System.getenv().getOrDefault("APP_PORT", "8081"));
        String baseUrl = System.getenv().getOrDefault("APP_BASE_URL", "http://127.0.0.1:" + port);

        HttpServer server = HttpServer.create(new InetSocketAddress("0.0.0.0", port), 0);
        server.createContext("/", exchange -> handleHealth(exchange));
        server.createContext("/api/orders", exchange -> {
            if ("GET".equalsIgnoreCase(exchange.getRequestMethod())
                    && exchange.getRequestURI().getPath().equals("/api/orders")) {
                handleListOrders(exchange);
            } else if ("GET".equalsIgnoreCase(exchange.getRequestMethod())) {
                handleGetOrder(exchange);
            } else {
                write(exchange, 405, "{\"error\":\"method not allowed\"}");
            }
        });
        server.createContext("/api/checkout", exchange -> handleCheckout(exchange));
        server.createContext("/api/cascade", exchange -> handleCascade(exchange, baseUrl));
        server.createContext("/api/error", exchange -> {
            LOG.severe("intentional.error");
            write(exchange, 500, "{\"error\":\"intentional failure for trace/error demos\"}");
        });
        server.setExecutor(Executors.newCachedThreadPool());
        LOG.info("demo-java-app listening on port " + port);
        server.start();
    }

    private static void handleHealth(HttpExchange exchange) throws IOException {
        LOG.info("health.check");
        write(exchange, 200,
                "{\"status\":\"ok\",\"service\":\"demo-java-app\","
                        + "\"message\":\"Hit /api/orders, /api/checkout, or /api/cascade to generate telemetry\"}");
    }

    private static void handleListOrders(HttpExchange exchange) throws IOException {
        simulateWork("db.list_orders", 15, 80);
        String body = "{\"orders\":[" + String.join(",", ORDERS.values()) + "]}";
        LOG.info("orders.list count=" + ORDERS.size());
        write(exchange, 200, body);
    }

    private static void handleGetOrder(HttpExchange exchange) throws IOException {
        String path = exchange.getRequestURI().getPath();
        String orderId = path.substring(path.lastIndexOf('/') + 1);
        simulateWork("db.get_order", 10, 60);
        String order = ORDERS.get(orderId);
        if (order == null) {
            LOG.warning("orders.not_found order_id=" + orderId);
            write(exchange, 404, "{\"error\":\"order not found\",\"order_id\":\"" + orderId + "\"}");
            return;
        }
        LOG.info("orders.get order_id=" + orderId);
        write(exchange, 200, order);
    }

    private static void handleCheckout(HttpExchange exchange) throws IOException {
        if (!"POST".equalsIgnoreCase(exchange.getRequestMethod())) {
            write(exchange, 405, "{\"error\":\"method not allowed\"}");
            return;
        }

        String item = "mystery-sku";
        int qty = 1;
        String raw = new String(exchange.getRequestBody().readAllBytes(), StandardCharsets.UTF_8);
        if (raw.contains("\"item\"")) {
            item = extractJsonString(raw, "item", item);
        }
        if (raw.contains("\"qty\"")) {
            qty = extractJsonInt(raw, "qty", qty);
        }

        LOG.info("checkout.start item=" + item + " qty=" + qty);
        simulateWork("checkout.validate", 20, 70);
        simulateWork("checkout.payment", 40, 180);

        if (ThreadLocalRandom.current().nextDouble() < 0.15) {
            LOG.severe("checkout.payment_failed item=" + item + " qty=" + qty);
            write(exchange, 402, "{\"error\":\"payment declined\",\"item\":\"" + item + "\",\"qty\":" + qty + "}");
            return;
        }

        String orderId = "ord-" + ThreadLocalRandom.current().nextInt(2000, 9999);
        String order = "{\"id\":\"" + orderId + "\",\"item\":\"" + item + "\",\"qty\":" + qty + ",\"status\":\"confirmed\"}";
        ORDERS.put(orderId, order);
        simulateWork("checkout.fulfill", 25, 100);
        LOG.info("checkout.success order_id=" + orderId);
        write(exchange, 201, order);
    }

    private static void handleCascade(HttpExchange exchange, String baseUrl) throws IOException {
        LOG.info("cascade.start");
        simulateWork("cascade.prepare", 10, 40);

        try {
            HttpClient client = HttpClient.newBuilder()
                    .connectTimeout(Duration.ofSeconds(5))
                    .build();

            HttpResponse<String> listResp = client.send(
                    HttpRequest.newBuilder(URI.create(baseUrl + "/api/orders")).GET().build(),
                    HttpResponse.BodyHandlers.ofString());
            if (listResp.statusCode() >= 400) {
                write(exchange, 502, "{\"error\":\"list orders failed\"}");
                return;
            }

            String firstId = "ord-1001";
            int idIdx = listResp.body().indexOf("\"id\":\"");
            if (idIdx >= 0) {
                int start = idIdx + 6;
                int end = listResp.body().indexOf('"', start);
                if (end > start) {
                    firstId = listResp.body().substring(start, end);
                }
            }

            HttpResponse<String> detailResp = client.send(
                    HttpRequest.newBuilder(URI.create(baseUrl + "/api/orders/" + firstId)).GET().build(),
                    HttpResponse.BodyHandlers.ofString());

            LOG.info("cascade.done order_id=" + firstId);
            write(exchange, 200,
                    "{\"message\":\"cascade complete\",\"selected\":" + detailResp.body() + "}");
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            write(exchange, 500, "{\"error\":\"interrupted\"}");
        }
    }

    private static void simulateWork(String label, int minMs, int maxMs) {
        int delayMs = ThreadLocalRandom.current().nextInt(minMs, maxMs + 1);
        LOG.info("work.start label=" + label + " delay_ms=" + delayMs);
        try {
            Thread.sleep(delayMs);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
        LOG.info("work.done label=" + label + " delay_ms=" + delayMs);
    }

    private static void write(HttpExchange exchange, int status, String body) throws IOException {
        byte[] bytes = body.getBytes(StandardCharsets.UTF_8);
        exchange.getResponseHeaders().set("Content-Type", "application/json");
        exchange.sendResponseHeaders(status, bytes.length);
        try (OutputStream os = exchange.getResponseBody()) {
            os.write(bytes);
        }
    }

    private static String extractJsonString(String json, String key, String fallback) {
        String needle = "\"" + key + "\"";
        int keyIdx = json.indexOf(needle);
        if (keyIdx < 0) {
            return fallback;
        }
        int colon = json.indexOf(':', keyIdx + needle.length());
        int startQuote = json.indexOf('"', colon + 1);
        int endQuote = json.indexOf('"', startQuote + 1);
        if (startQuote < 0 || endQuote < 0) {
            return fallback;
        }
        return json.substring(startQuote + 1, endQuote);
    }

    private static int extractJsonInt(String json, String key, int fallback) {
        String needle = "\"" + key + "\"";
        int keyIdx = json.indexOf(needle);
        if (keyIdx < 0) {
            return fallback;
        }
        int colon = json.indexOf(':', keyIdx + needle.length());
        if (colon < 0) {
            return fallback;
        }
        int i = colon + 1;
        while (i < json.length() && Character.isWhitespace(json.charAt(i))) {
            i++;
        }
        int j = i;
        while (j < json.length() && Character.isDigit(json.charAt(j))) {
            j++;
        }
        if (j == i) {
            return fallback;
        }
        return Integer.parseInt(json.substring(i, j));
    }
}
