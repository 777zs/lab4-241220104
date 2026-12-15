#!/bin/bash
# 取 ESBMC 对名额模型的反例取值
set -u
ESBMC=/mnt/d/Deepseek/tools/esbmc/release/bin/esbmc
cd /lab4/test/formal || exit 1
"$ESBMC" capacity_invariant.c --unwind 1 --trace > /tmp/esbmc_trace.txt 2>&1
echo "---- 反例中的变量 ----"
grep -E "total=|remaining=|confirmed=|pendingPay=|replacement=|^  r=" /tmp/esbmc_trace.txt | head -12
echo
echo "---- 反例的赋值段 ----"
sed -n '/Violated property/,/^$/p' /tmp/esbmc_trace.txt | head -20
