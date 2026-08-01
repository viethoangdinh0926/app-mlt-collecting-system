#!/usr/bin/env bash
# Export files from dependency images into ./artifacts for local COPY in Dockerfiles.
#
#   ./export-artifacts.sh otel   # after: docker-compose --profile build-sdk build otel-cpp-sdk
#   ./export-artifacts.sh app    # after: docker-compose --profile build-app build native-sdk-app-build
#   ./export-artifacts.sh all    # both (default)
set -eu

ROOT="$(cd "$(dirname "$0")" && pwd)"
ART="${ROOT}/artifacts"
MODE="${1:-all}"

OTEL_IMAGE="${OTEL_SDK_IMAGE:-otel-cpp-sdk:v1.18.0}"
APP_IMAGE="${APP_BUILD_IMAGE:-demo-native-sdk-app-build:latest}"

export_path_from_image() {
  local image="$1"
  local src="$2"
  local dest="$3"
  local cid

  if ! docker image inspect "$image" >/dev/null 2>&1; then
    printf 'error: image not found: %s\n' "$image" >&2
    printf 'build it first, then re-run this script.\n' >&2
    exit 1
  fi

  rm -rf "$dest"
  mkdir -p "$(dirname "$dest")"

  cid="$(docker create "$image")"
  if ! docker cp "$cid:$src" "$dest"; then
    docker rm -f "$cid" >/dev/null 2>&1 || true
    exit 1
  fi
  docker rm -f "$cid" >/dev/null
  printf 'exported %s:%s -> %s\n' "$image" "$src" "$dest"
}

export_otel() {
  mkdir -p "$ART"
  # Image contains /opt/otel/{lib,include,...} → artifacts/otel/{lib,include,...}
  export_path_from_image "$OTEL_IMAGE" /opt/otel "${ART}/otel"
}

export_app() {
  mkdir -p "${ART}/bin"
  export_path_from_image "$APP_IMAGE" /out/demo-native-sdk-app "${ART}/bin/demo-native-sdk-app"
  chmod +x "${ART}/bin/demo-native-sdk-app"
}

case "$MODE" in
  otel) export_otel ;;
  app) export_app ;;
  all)
    export_otel
    export_app
    ;;
  *)
    printf 'usage: %s [otel|app|all]\n' "$0" >&2
    exit 1
    ;;
esac

printf 'done. artifacts under %s\n' "$ART"
