#!/bin/bash
# 修复验证：用同一批崩溃样本和同一套模糊测试打修复后的代码
set -u
PROJ=/lab4/project
OUT=/lab4/test/fuzz
B=/tmp/fuzz_fixed
FUZZ_OUT=/tmp/fuzz_fixed_out

rm -rf "$B" "$FUZZ_OUT"
mkdir -p "$B" "$FUZZ_OUT"

echo "================ 编译修复后的模糊测试目标 ================"
cd "$PROJ" || exit 1
mapfile -t SRC < <(find src -name '*.cpp' ! -name 'main.cpp' | sort)
afl-clang-fast++ -std=c++17 -O1 -g -I src \
  "$OUT/fuzz_checkin.cpp" "${SRC[@]}" -pthread -o "$B/fuzz_checkin" \
  2> /tmp/fixed_build.log
if [ $? -ne 0 ]; then echo "编译失败"; head -20 /tmp/fixed_build.log; exit 1; fi
echo "编译通过"

echo
echo "================ 用原来的 6 个崩溃样本复打 ================"
for f in "$OUT"/crashes/crash_*.bin; do
  set +e
  "$B/fuzz_checkin" "$f" > /tmp/fixed_out.txt 2>&1
  code=$?
  set -e
  printf '  %-14s 退出码 %-4s %s\n' "$(basename "$f")" "$code" \
    "$([ $code -eq 0 ] && echo '已修复：正常返回' || echo '仍然崩溃')"
done

echo
echo "================ 再跑 60 秒模糊测试 ================"
export AFL_SKIP_CPUFREQ=1
export AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1
export AFL_NO_UI=1
timeout 75 afl-fuzz -i "$OUT/seeds" -o "$FUZZ_OUT" -V 60 \
  -- "$B/fuzz_checkin" @@ > "$OUT/afl_run_fixed.log" 2>&1
echo "崩溃样本数：$(ls "$FUZZ_OUT"/default/crashes 2>/dev/null | grep -c '^id:')"
tail -5 "$FUZZ_OUT/default/fuzzer_stats" 2>/dev/null | sed 's/^/  /'
