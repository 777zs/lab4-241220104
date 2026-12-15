#!/bin/bash
# Integration test: eight modules chained through the facade.
set -u
cd /lab4/project || exit 1
OUT=/lab4/test/integration
B=/tmp/integration_build
rm -rf "$B" && mkdir -p "$B"

echo "================ build ================"
mapfile -t SRC < <(find src -name '*.cpp' ! -name 'main.cpp' | sort)
g++ -std=c++17 -O1 -g -I src "$OUT/integration_test.cpp" "${SRC[@]}" \
  -pthread -o "$B/integration_test" 2> "$OUT/build_stderr.txt"
rc=$?
echo "build exit=$rc"
if [ $rc -ne 0 ]; then head -40 "$OUT/build_stderr.txt"; exit 1; fi

echo
echo "================ run ================"
rm -rf /tmp/lab4_integration_data
"$B/integration_test" 2>&1 | tee "$OUT/integration_output.txt" | tail -40
echo
echo "exit code: ${PIPESTATUS[0]}"