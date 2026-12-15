#!/bin/bash
# CBMC 有界模型检验：名额守恒与姓名后缀取子串边界
set -u
OUT=/lab4/test/formal
cd "$OUT" || exit 1

echo "================ 模型一：名额守恒与下限判定 ================"
cbmc capacity_invariant.c --unwind 1 2>&1 | tail -8 | tee cbmc_capacity.txt

echo
echo "================ 模型二：姓名后缀下标（含修复前版本） ================"
cbmc name_suffix_check.c --unwind 1 2>&1 | tail -22 | tee cbmc_suffix.txt

echo
echo "================ 模型二：去掉缺陷断言后复验 ================"
sed 's/^  assert(bad <= len);$/  \/\/ 已删除缺陷断言/' name_suffix_check.c \
  > /tmp/suffix_fixed.c
cbmc /tmp/suffix_fixed.c --unwind 1 2>&1 | tail -4 | tee cbmc_suffix_fixed.txt

echo
echo "================ 缺陷反例：变量取值 ================"
cbmc name_suffix_check.c --unwind 1 --trace 2>&1 \
  | grep -E "len=|bad=|pos=|assertion.2" | head -8 | tee cbmc_suffix_trace.txt
