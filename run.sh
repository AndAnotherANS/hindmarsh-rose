#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"
BIN_PATH="$BUILD_DIR/hr_chaos_proof"
LOGS_DIR="$SCRIPT_DIR/logs"

get_nproc() {
  nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1
}

TIMESTAMP="$(date -u +%Y%m%d_%H%M%SZ)"
LOG_PATH="$LOGS_DIR/proof_${TIMESTAMP}.log"
CSV_PATH="$LOGS_DIR/hset_boxes_${TIMESTAMP}.csv"
THREADS="${OMP_NUM_THREADS:-$(get_nproc)}"
BACKGROUND=false
FOREGROUND_INTERNAL=false
SKIP_SETUP=false

usage() {
  cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Build (installing CAPD/dependencies if needed), run hr_chaos_proof, and log results to a file.

Options:
  --log <path>       Log file path (default: logs/proof_<timestamp>.log)
  --csv <path>       CSV output path (default: logs/hset_boxes_<timestamp>.csv)
  --no-csv           Skip saving box CSV output (passes /dev/null)
  --threads <N>      Set OMP_NUM_THREADS (default: all available cores, currently ${THREADS})
  --bg, --background Run detached in the background via nohup (safe for SSH disconnects)
  --skip-setup       Skip dependency/CAPD setup and incremental build checks
  -h, --help         Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --log)
      LOG_PATH="$2"
      shift 2
      ;;
    --csv)
      CSV_PATH="$2"
      shift 2
      ;;
    --no-csv)
      CSV_PATH="/dev/null"
      shift
      ;;
    --threads)
      THREADS="$2"
      shift 2
      ;;
    --bg|--background)
      BACKGROUND=true
      shift
      ;;
    --_fg)
      FOREGROUND_INTERNAL=true
      shift
      ;;
    --skip-setup)
      SKIP_SETUP=true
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

resolve_path() {
  local p="$1"
  if [[ "$p" == "/dev/null" ]]; then
    echo "/dev/null"
    return
  fi
  local dir base
  dir="$(dirname "$p")"
  base="$(basename "$p")"
  mkdir -p "$dir"
  echo "$(cd "$dir" && pwd)/$base"
}

mkdir -p "$LOGS_DIR"
LOG_PATH="$(resolve_path "$LOG_PATH")"
CSV_PATH="$(resolve_path "$CSV_PATH")"

if [[ "$BACKGROUND" == "true" && "$FOREGROUND_INTERNAL" == "false" ]]; then
  : > "$LOG_PATH"
  ln -sfn "$LOG_PATH" "$LOGS_DIR/latest.log"

  cmd=("$SCRIPT_DIR/$(basename "$0")" --_fg --log "$LOG_PATH" --csv "$CSV_PATH" --threads "$THREADS")
  if [[ "$SKIP_SETUP" == "true" ]]; then
    cmd+=(--skip-setup)
  fi

  nohup "${cmd[@]}" </dev/null >/dev/null 2>&1 &
  pid=$!
  echo "$pid" > "$LOGS_DIR/proof.pid"

  echo "Started hr_chaos_proof in background (PID: $pid)"
  echo "  Log file : $LOG_PATH (symlink: $LOGS_DIR/latest.log)"
  echo "  CSV file : $CSV_PATH"
  echo "  Threads  : $THREADS"
  echo ""
  echo "Monitor live output:"
  echo "  tail -f \"$LOGS_DIR/latest.log\""
  echo "Check process status:"
  echo "  ps -p $pid"
  exit 0
fi

if [[ "$FOREGROUND_INTERNAL" == "false" ]]; then
  : > "$LOG_PATH"
fi
ln -sfn "$LOG_PATH" "$LOGS_DIR/latest.log"

format_duration() {
  local total="$1"
  local h=$((total / 3600))
  local m=$(((total % 3600) / 60))
  local s=$((total % 60))
  printf "%02dh %02dm %02ds (%ds)" "$h" "$m" "$s" "$total"
}

print_metadata() {
  local cpu_model mem_total git_commit git_branch git_dirty
  cpu_model="$(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | xargs || echo 'unknown')"
  mem_total="$(free -h 2>/dev/null | awk '/^Mem:/ {print $2}' || echo 'unknown')"
  if git -C "$SCRIPT_DIR" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    git_branch="$(git -C "$SCRIPT_DIR" rev-parse --abbrev-ref HEAD 2>/dev/null || echo 'unknown')"
    git_commit="$(git -C "$SCRIPT_DIR" rev-parse --short HEAD 2>/dev/null || echo 'unknown')"
    if [[ -n "$(git -C "$SCRIPT_DIR" status --porcelain 2>/dev/null)" ]]; then
      git_dirty=" (dirty)"
    else
      git_dirty=""
    fi
  else
    git_branch="n/a"
    git_commit="n/a"
    git_dirty=""
  fi

  echo "============================================================"
  echo "Hindmarsh-Rose Multi-Section Chaos Proof"
  echo "============================================================"
  echo "Started (UTC) : $(date -u '+%Y-%m-%d %H:%M:%S UTC')"
  echo "Hostname      : $(hostname 2>/dev/null || echo 'unknown')"
  echo "CPU           : ${cpu_model}"
  echo "vCPUs         : $(get_nproc)"
  echo "Memory        : ${mem_total}"
  echo "Git           : ${git_branch} @ ${git_commit}${git_dirty}"
  echo "OMP_NUM_THREADS: ${THREADS}"
  echo "Log file      : ${LOG_PATH}"
  echo "CSV output    : ${CSV_PATH}"
  echo "============================================================"
}

ensure_built() {
  if [[ "$SKIP_SETUP" == "true" ]]; then
    if [[ ! -x "$BIN_PATH" ]]; then
      echo "[run] Error: --skip-setup specified, but binary not found at $BIN_PATH" >&2
      return 1
    fi
    return 0
  fi

  local need_setup=false
  if [[ ! -x "$BIN_PATH" ]] || [[ ! -f "$BUILD_DIR/CMakeCache.txt" ]]; then
    need_setup=true
  else
    local cached_src
    cached_src="$(grep -E '^CMAKE_HOME_DIRECTORY:INTERNAL=' "$BUILD_DIR/CMakeCache.txt" | cut -d= -f2- || true)"
    if [[ -n "$cached_src" && "$cached_src" != "$SCRIPT_DIR" ]]; then
      need_setup=true
    fi
  fi

  if [[ "$need_setup" == "true" ]]; then
    "$SCRIPT_DIR/setup.sh"
  else
    echo "[run] Updating build..."
    cmake --build "$BUILD_DIR" -j"$(get_nproc)"
  fi
}

set +e
{
  start_epoch="$(date +%s)"
  print_metadata

  if ! ensure_built; then
    echo "[run] Build/setup failed."
    exit 1
  fi

  echo "[run] Launching hr_chaos_proof..."
  export OMP_NUM_THREADS="$THREADS"
  if command -v stdbuf >/dev/null 2>&1; then
    stdbuf -oL -eL "$BIN_PATH" "$CSV_PATH"
  else
    "$BIN_PATH" "$CSV_PATH"
  fi
  bin_exit=$?

  end_epoch="$(date +%s)"
  elapsed=$((end_epoch - start_epoch))

  echo "============================================================"
  echo "Finished (UTC): $(date -u '+%Y-%m-%d %H:%M:%S UTC')"
  echo "Elapsed       : $(format_duration "$elapsed")"
  echo "Exit code     : ${bin_exit}"
  echo "Log saved to  : ${LOG_PATH}"
  if [[ "$CSV_PATH" != "/dev/null" ]]; then
    echo "CSV saved to  : ${CSV_PATH}"
  fi
  echo "============================================================"
  exit "$bin_exit"
} 2>&1 | tee -a "$LOG_PATH"
EXIT_CODE=${PIPESTATUS[0]}
set -e

exit "$EXIT_CODE"
