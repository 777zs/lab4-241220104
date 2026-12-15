#!/bin/bash
# Unit tests for the domain layer (state machine + entities), with gcov.
set -u
cd /lab4/project || exit 1
OUT=/lab4/test/unit
B=/tmp/unit_build
rm -rf "$B" && mkdir -p "$B"

echo "================ build (with --coverage) ================"
g++ -std=c++17 -O0 -g --coverage -I src \
  "$OUT/test_state_machine.cpp" "$OUT/test_domain_entities.cpp" \
  src/domain/domain.cpp src/common/common.cpp src/common/clock.cpp \
  src/common/crypto.cpp \
  -lgtest -lgtest_main -pthread -o "$B/unit_tests" 2> "$OUT/build_warnings.txt"
rc=$?
echo "build exit=$rc  (stderr saved to test/unit/build_warnings.txt)"
if [ $rc -ne 0 ]; then head -30 "$OUT/build_warnings.txt"; exit 1; fi

echo
echo "================ run ================"
"$B/unit_tests" --gtest_color=no > "$OUT/gtest_output.txt" 2>&1
echo "run exit=$?"
tail -4 "$OUT/gtest_output.txt"

echo
echo "================ coverage: line ================"
gcovr "$B" --root . --filter 'src/domain/domain\.cpp' --txt --txt-metric line \
      2>/dev/null | tail -6
echo
echo "================ coverage: branch ================"
gcovr "$B" --root . --filter 'src/domain/domain\.cpp' --txt --txt-metric branch \
      2>/dev/null | tail -5

gcovr "$B" --root . --filter 'src/domain/domain\.cpp' --txt --txt-metric line \
      > "$OUT/coverage_domain.txt" 2>/dev/null
gcovr "$B" --root . --filter 'src/domain/domain\.cpp' --html-details \
      "$OUT/coverage.html" >/dev/null 2>&1
echo "artifacts: test/unit/{gtest_output.txt,coverage_domain.txt,coverage.html}"