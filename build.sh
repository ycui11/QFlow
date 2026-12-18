#!/usr/bin/env bash
# Configure, build, and test QFlow on Linux, including market data recorders.
#
# Usage:
#   bash build.sh                 # configure + build + run tests
#   bash build.sh --clear         # wipe build/ first
#   bash build.sh --release       # Release build
#   bash build.sh --no-test       # skip ctest
#   bash build.sh --run           # also run ./build/qflow_cli
#   bash build.sh --clear --run

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ROOT}/build"
BUILD_TYPE="Debug"
CLEAR=0
RUN=0
RUN_TESTS=1

usage() {
  cat <<'EOF'
Usage: bash build.sh [options]

Options:
  --clear      Remove the build/ directory before configuring
  --debug      CMAKE_BUILD_TYPE=Debug (default)
  --release    CMAKE_BUILD_TYPE=Release
  --no-test    Skip running ctest after the build
  --run        Run ./build/qflow_cli after a successful build
  -h, --help   Show this help
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --clear) CLEAR=1 ;;
    --debug) BUILD_TYPE="Debug" ;;
    --release) BUILD_TYPE="Release" ;;
    --no-test) RUN_TESTS=0 ;;
    --run) RUN=1 ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
  shift
done

if ! command -v cmake >/dev/null 2>&1; then
  echo "error: cmake not found. Install CMake with your system package manager." >&2
  exit 1
fi

if [[ "${CLEAR}" -eq 1 ]]; then
  echo "==> clearing ${BUILD_DIR}"
  rm -rf "${BUILD_DIR}"
fi

# The market data recorders are part of the default build. Python bindings are
# opt-in because their first build downloads pybind11.
CMAKE_ARGS=(-S "${ROOT}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
  -DQFLOW_BUILD_CRYPTO="${QFLOW_BUILD_CRYPTO:-ON}"
  -DQFLOW_BUILD_EQUITIES="${QFLOW_BUILD_EQUITIES:-ON}"
  -DQFLOW_BUILD_PYTHON="${QFLOW_BUILD_PYTHON:-OFF}")

echo "==> configuring (${BUILD_TYPE})"
cmake "${CMAKE_ARGS[@]}"

echo "==> building"
cmake --build "${BUILD_DIR}"

if [[ "${RUN_TESTS}" -eq 1 ]]; then
  echo "==> testing"
  ctest --test-dir "${BUILD_DIR}" --output-on-failure
fi

if [[ "${RUN}" -eq 1 ]]; then
  echo "==> running qflow_cli"
  "${BUILD_DIR}/qflow_cli" "${ROOT}/data/demo_ticks.csv"
fi

echo "==> done"
