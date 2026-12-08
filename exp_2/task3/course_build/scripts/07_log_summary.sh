#!/usr/bin/env bash
set -u
LOG=$(ls -t /home/chest/task3-led-artifacts/logs/*_course_full_build.log 2>/dev/null | head -1)
if [ -z "$LOG" ]; then
  echo "No course build log found under /home/chest/task3-led-artifacts/logs" >&2
  exit 2
fi
CLEAN="${LOG%.log}.clean.log"
# Strip ANSI colour sequences for the readable copy.
sed -r 's/\x1B\[[0-9;]*[mK]//g' "$LOG" > "$CLEAN"
echo "log_lines=$(wc -l < "$CLEAN")"
echo "warning_count=$(grep -c 'warning:' "$CLEAN" || true)"
echo "error_count=$(grep -c 'error:' "$CLEAN" || true)"
echo "=== build-start/end ==="
grep -nE 'task3 course LED build|root=|host=|python=|compiler=|command=|HIHOPE-HH-SLHSP104 build success|Cost time|BUILD_EXIT_CODE|LOG=' "$CLEAN" | head -20
echo
echo "=== warnings (first 40) ==="
grep -nE 'warning:|WARNING' "$CLEAN" | head -40 || true
echo
echo "=== errors (first 20) ==="
grep -nE 'error:|ERROR' "$CLEAN" | head -20 || true
echo
echo "=== tail 30 ==="
tail -30 "$CLEAN"
