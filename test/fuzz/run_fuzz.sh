#!/bin/bash
# AFL++ fuzzing of CheckinService::verify on the planted-defect copy.
set -u
SRCROOT=/planted/project
OUT=/lab4/test/fuzz
B=/tmp/fuzz_build
FUZZ_OUT=/tmp/fuzz_out

rm -rf "$B" "$FUZZ_OUT"
mkdir -p "$B" "$FUZZ_OUT" "$OUT/seeds"

# 种子语料：报名编号、入场码、姓名后四位、以及几条畸形输入
printf 'E-1020' > "$OUT/seeds/enroll_no"
printf 'E-1020-003' > "$OUT/seeds/entry_code"
printf '张士博' > "$OUT/seeds/name_full"
printf '士博' > "$OUT/seeds/name_short"
printf 'E' > "$OUT/seeds/one_char"
printf 'x' > "$OUT/seeds/single"
printf 'E-1020-003-9' > "$OUT/seeds/long"

echo "================ build with afl-clang-fast + ASAN ================"
cd "$SRCROOT" || exit 1
mapfile -t SRC < <(find src -name '*.cpp' ! -name 'main.cpp' | sort)
afl-clang-fast++ -std=c++17 -O1 -g -I src \
  "$OUT/fuzz_checkin.cpp" "${SRC[@]}" -pthread -o "$B/fuzz_checkin" \
  2> "$OUT/build_stderr.txt"
rc=$?
echo "build exit=$rc"
if [ $rc -ne 0 ]; then head -30 "$OUT/build_stderr.txt"; exit 1; fi

echo
echo "================ afl-fuzz (60s) ================"
export AFL_SKIP_CPUFREQ=1
export AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1
export AFL_NO_UI=1
export ASAN_OPTIONS=detect_leaks=0
timeout 75 afl-fuzz -i "$OUT/seeds" -o "$FUZZ_OUT" -V 60 \
  -- "$B/fuzz_checkin" @@ > "$OUT/afl_run.log" 2>&1

echo "---- 运行摘要 ----"
grep -E "^(american|  cycles|  exec|  crashes|Overall|  total)" "$OUT/afl_run.log" | tail -12
ls "$FUZZ_OUT"/default/crashes 2>/dev/null | head -10
echo "崩溃样本数：$(ls "$FUZZ_OUT"/default/crashes 2>/dev/null | grep -c '^id:')"