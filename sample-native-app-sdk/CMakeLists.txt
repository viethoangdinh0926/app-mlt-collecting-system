cmake_minimum_required(VERSION 3.16)
project(demo-native-sdk-app LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(nlohmann_json CONFIG REQUIRED)
find_package(opentelemetry-cpp CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(CURL REQUIRED)
find_package(Protobuf REQUIRED)

add_library(otel_tracing STATIC otel_tracing.cpp otel_tracing.h)
target_include_directories(otel_tracing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(otel_tracing PUBLIC
  opentelemetry-cpp::otlp_http_exporter
  opentelemetry-cpp::otlp_http_metric_exporter
  opentelemetry-cpp::trace
  opentelemetry-cpp::metrics
  opentelemetry-cpp::common
  opentelemetry-cpp::resources
  Threads::Threads
  CURL::libcurl
  protobuf::libprotobuf
)

add_executable(demo-native-sdk-app server.cpp)
target_link_libraries(demo-native-sdk-app PRIVATE otel_tracing)

install(TARGETS demo-native-sdk-app RUNTIME DESTINATION bin)
