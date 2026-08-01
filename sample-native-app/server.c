/*
 * Minimal Linux native HTTP server (no OpenTelemetry SDK).
 * Telemetry is captured out-of-process by OpenTelemetry eBPF Instrumentation (OBI).
 */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define BUF_SIZE 8192

static volatile sig_atomic_t running = 1;

static void on_signal(int sig) {
    (void)sig;
    running = 0;
}

static void sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static int simulate_work(const char *label, int min_ms, int max_ms) {
    int delay = min_ms + (int)(rand() % (max_ms - min_ms + 1));
    fprintf(stderr, "work.start label=%s delay_ms=%d\n", label, delay);
    sleep_ms(delay);
    fprintf(stderr, "work.done label=%s delay_ms=%d\n", label, delay);
    return delay;
}

static void send_response(int client, int status, const char *status_text, const char *body) {
    char header[512];
    int body_len = (int)strlen(body);
    int header_len = snprintf(
        header,
        sizeof(header),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %d\r\n"
        "Connection: close\r\n"
        "\r\n",
        status,
        status_text,
        body_len);
    if (header_len > 0) {
        (void)write(client, header, (size_t)header_len);
    }
    (void)write(client, body, (size_t)body_len);
}

static void handle_request(int client, const char *req) {
    if (strncmp(req, "GET / ", 6) == 0 || strncmp(req, "GET /HTTP", 9) == 0) {
        fprintf(stderr, "health.check\n");
        send_response(
            client,
            200,
            "OK",
            "{\"status\":\"ok\",\"service\":\"demo-native-app\","
            "\"message\":\"Hit /api/orders, /api/checkout, or /api/work to generate telemetry\"}");
        return;
    }

    if (strncmp(req, "GET /api/orders", 15) == 0) {
        simulate_work("db.list_orders", 15, 80);
        fprintf(stderr, "orders.list\n");
        send_response(
            client,
            200,
            "OK",
            "{\"orders\":["
            "{\"id\":\"ord-1001\",\"item\":\"observability-mug\",\"status\":\"shipped\"},"
            "{\"id\":\"ord-1002\",\"item\":\"trace-tee\",\"status\":\"processing\"},"
            "{\"id\":\"ord-1003\",\"item\":\"span-sticker-pack\",\"status\":\"pending\"}"
            "]}");
        return;
    }

    if (strncmp(req, "POST /api/checkout", 18) == 0) {
        fprintf(stderr, "checkout.start\n");
        simulate_work("checkout.validate", 20, 70);
        simulate_work("checkout.payment", 40, 180);
        if ((rand() % 100) < 15) {
            fprintf(stderr, "checkout.payment_failed\n");
            send_response(client, 402, "Payment Required",
                          "{\"error\":\"payment declined\"}");
            return;
        }
        simulate_work("checkout.fulfill", 25, 100);
        fprintf(stderr, "checkout.success\n");
        send_response(
            client,
            201,
            "Created",
            "{\"id\":\"ord-native\",\"item\":\"native-widget\",\"qty\":1,\"status\":\"confirmed\"}");
        return;
    }

    if (strncmp(req, "GET /api/work", 13) == 0) {
        fprintf(stderr, "work.endpoint\n");
        simulate_work("cpu.burst", 50, 200);
        send_response(client, 200, "OK", "{\"message\":\"native work complete\"}");
        return;
    }

    if (strncmp(req, "GET /api/error", 14) == 0) {
        fprintf(stderr, "intentional.error\n");
        send_response(client, 500, "Internal Server Error",
                      "{\"error\":\"intentional failure for trace/error demos\"}");
        return;
    }

    send_response(client, 404, "Not Found", "{\"error\":\"not found\"}");
}

int main(void) {
    const char *port_env = getenv("APP_PORT");
    int port = port_env ? atoi(port_env) : 8082;
    if (port <= 0) {
        port = 8082;
    }

    srand((unsigned)time(NULL) ^ (unsigned)getpid());
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket");
        return 1;
    }

    int yes = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(server_fd);
        return 1;
    }

    if (listen(server_fd, 64) < 0) {
        perror("listen");
        close(server_fd);
        return 1;
    }

    fprintf(stderr, "demo-native-app listening on port %d\n", port);

    while (running) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        int client = accept(server_fd, (struct sockaddr *)&client_addr, &client_len);
        if (client < 0) {
            if (!running) {
                break;
            }
            perror("accept");
            continue;
        }

        char buf[BUF_SIZE];
        ssize_t n = read(client, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            handle_request(client, buf);
        }
        close(client);
    }

    close(server_fd);
    return 0;
}
