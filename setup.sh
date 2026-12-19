#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"

FORCE_CAPD=false
CLEAN_BUILD=false

usage() {
  cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Install system dependencies, build/install CAPD (if missing), and build hr_chaos_proof.

Options:
  --force-capd    Rebuild and reinstall CAPD even if already detected
  --clean-build   Remove existing build/ directory before configuring CMake
  -h, --help      Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --force-capd)
      FORCE_CAPD=true
      shift
      ;;
    --clean-build)
      CLEAN_BUILD=true
      shift
      ;;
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
done

if [[ "${EUID:-$(id -u)}" -eq 0 ]]; then
  SUDO=""
else
  SUDO="sudo"
fi

get_nproc() {
  nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1
}

capd_is_installed() {
  if [[ -n "${CAPD_DIR:-}" && -f "${CAPD_DIR}/capdConfig.cmake" ]]; then
    return 0
  fi
  local candidate
  for candidate in \
    /usr/local/lib/cmake/capd/capdConfig.cmake \
    /usr/local/lib64/cmake/capd/capdConfig.cmake \
    /usr/lib/cmake/capd/capdConfig.cmake \
    /usr/lib/x86_64-linux-gnu/cmake/capd/capdConfig.cmake; do
    if [[ -f "$candidate" ]]; then
      return 0
    fi
  done
  if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists capd 2>/dev/null; then
    return 0
  fi
  return 1
}

install_apt_deps() {
  echo "[setup] Installing system dependencies via apt-get..."
  $SUDO apt-get update
  DEBIAN_FRONTEND=noninteractive $SUDO apt-get install -y --no-install-recommends \
    ca-certificates \
    build-essential \
    cmake \
    git \
    pkg-config \
    libgmp-dev \
    libmpfr-dev \
    libboost-dev
}

install_capd() {
  local capd_repo="${CAPD_REPO_URL:-https://github.com/CAPDGroup/CAPD.git}"
  local capd_ref="${CAPD_REF:-}"
  local capd_src="${CAPD_SRC_DIR:-/tmp/capd-src}"
  local jobs
  jobs="$(get_nproc)"

  echo "[setup] Building and installing CAPD from ${capd_repo} using ${jobs} threads..."
  rm -rf "$capd_src"

  if [[ -n "$capd_ref" ]]; then
    git clone --depth 1 --branch "$capd_ref" --recursive "$capd_repo" "$capd_src"
  else
    git clone --depth 1 --recursive "$capd_repo" "$capd_src"
  fi

  cmake -S "$capd_src" -B "$capd_src/build" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr/local \
    -DCAPD_ENABLE_MULTIPRECISION=ON

  cmake --build "$capd_src/build" -j"$jobs"
  $SUDO cmake --install "$capd_src/build"

  if command -v ldconfig >/dev/null 2>&1; then
    $SUDO ldconfig
  fi

  if [[ "$capd_src" == /tmp/* ]]; then
    rm -rf "$capd_src"
  fi
  echo "[setup] CAPD installed to /usr/local."
}

if [[ "$FORCE_CAPD" == "true" ]] || ! capd_is_installed; then
  if command -v apt-get >/dev/null 2>&1; then
    install_apt_deps
  else
    echo "[setup] Error: CAPD was not found and apt-get is unavailable on this OS." >&2
    echo "[setup] Please install CMake, GCC/G++, GMP, MPFR, Boost, and CAPD manually, then re-run." >&2
    exit 1
  fi
  install_capd
else
  echo "[setup] CAPD already detected; skipping CAPD installation."
fi

if [[ "$CLEAN_BUILD" == "true" && -d "$BUILD_DIR" ]]; then
  echo "[setup] Removing existing build directory..."
  rm -rf "$BUILD_DIR"
elif [[ -f "$BUILD_DIR/CMakeCache.txt" ]]; then
  cached_src="$(grep -E '^CMAKE_HOME_DIRECTORY:INTERNAL=' "$BUILD_DIR/CMakeCache.txt" | cut -d= -f2- || true)"
  if [[ -n "$cached_src" && "$cached_src" != "$SCRIPT_DIR" ]]; then
    echo "[setup] Existing CMakeCache.txt points to '$cached_src' instead of '$SCRIPT_DIR'; cleaning build/..."
    rm -rf "$BUILD_DIR"
  fi
fi

jobs="$(get_nproc)"
echo "[setup] Configuring and building hr_chaos_proof (${jobs} threads)..."
cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" -j"$jobs"

echo "[setup] Build complete: $BUILD_DIR/hr_chaos_proof"
