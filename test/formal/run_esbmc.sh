#!/bin/bash
# ESBMC 有界模型检验：名额守恒模型与姓名后缀模型
set -u
ESBMC=/mnt/d/Deepseek/tools/esbmc/release/bin/esbmc
OUT=/lab4/test/formal
cd "$OUT" || exit 1

echo "================ 工具版本 ================"
"$ESBMC" --version 2>&1 | head -3 | tee esbmc_version.txt

echo
echo "================ 模型一：名额守恒与下限判定 ================"
"$ESBMC" capacity_invariant.c --unwind 1 2>&1 | tail -10 | tee esbmc_capacity.txt

echo
echo "================ 模型二：姓名后缀下标（修复前） ================"
"$ESBMC" name_suffix_check.c --unwind 1 2>&1 | tail -14 | tee esbmc_suffix.txt

echo
echo "================ 模型二：去掉缺陷断言后复验 ================"
sed 's/^  assert(bad <= len);$/  \/\/ 已删除缺陷断言/' name_suffix_check.c \
  > /tmp/suffix_fixed.c
"$ESBMC" /tmp/suffix_fixed.c --unwind 1 2>&1 | tail -6 | tee esbmc_suffix_fixed.txt

echo
echo "================ 缺陷反例取值 ================"
"$ESBMC" name_suffix_check.c --unwind 1 2>&1 \
  | grep -E "len=|bad=|Violated|assertion" | head -10 | tee esbmc_suffix_trace.txt
