#!/usr/bin/env bash
set -u
cd /mnt/e/project_jetsonSmartCar/exp_3/task8 || exit 2
sha256sum -c SHA256SUMS > /home/chest/task8-sha-check.log 2>&1
rc=$?
ok=$(grep -c ': OK$' /home/chest/task8-sha-check.log)
bad=$(grep -vc ': OK$' /home/chest/task8-sha-check.log)
echo "SHA_CHECK_RC=$rc"
echo "OK_LINES=$ok"
echo "NON_OK_LINES=$bad"
if [ "$bad" -ne 0 ]; then
  grep -v ': OK$' /home/chest/task8-sha-check.log | head -20
fi
exit "$rc"
