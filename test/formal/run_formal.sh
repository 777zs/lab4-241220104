#!/bin/bash
# 两个有界模型检验器（ESBMC 8.8 / CBMC 5.95）跑同一组模型
set -u
ESBMC=/mnt/d/Deepseek/tools/esbmc/release/bin/esbmc
OUT=/lab4/test/formal
cd "$OUT" || exit 1

sed 's/^  assert(bad <= len);$/  \/\/ 已删除缺陷断言/' name_suffix_check.c \
  > /tmp/suffix_fixed.c

run() {   # run 工具名 输出前缀
  local tool="$1" prefix="$2"
  echo "================ ${prefix} ================"

  echo "---- 模型一：名额守恒与下限判定 ----"
  $tool capacity_invariant.c --unwind 1 > "${prefix}_capacity.txt" 2>&1
  grep -E "PASSED|FAILED|SUCCESSFUL|FAILED$|VERIFICATION" "${prefix}_capacity.txt" \
    | head -8

  echo "---- 模型二：姓名后缀（修复前，应报缺陷）----"
  $tool name_suffix_check.c --unwind 1 > "${prefix}_suffix.txt" 2>&1
  grep -E "PASSED|FAILED|VERIFICATION|len=|bad=|Violated" "${prefix}_suffix.txt" | head -10

  echo "---- 模型二：去掉缺陷断言后（应通过）----"
  $tool /tmp/suffix_fixed.c --unwind 1 > "${prefix}_suffix_fixed.txt" 2>&1
  grep -E "PASSED|FAILED|VERIFICATION" "${prefix}_suffix_fixed.txt" | head -4
  echo
}

"$ESBMC" --version > /tmp/esbmc_version.txt 2>&1
head -1 /tmp/esbmc_version.txt
cbmc --version > /tmp/cbmc_version.txt 2>&1
cat /tmp/cbmc_version.txt
echo

run "$ESBMC" esbmc
run "cbmc" cbmc
