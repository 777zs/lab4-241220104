#!/bin/bash
# 用 -ftrivial-auto-var-init=pattern 把未初始化变量填成脏值，
# 在本地复现"换台机器就失败"的问题。
set -u
cd /lab4/project || exit 1
OUT=/lab4/test/unit
B=/tmp/poison_build
rm -rf "$B" && mkdir -p "$B"

echo "==== 编译（脏值模式）===="
g++ -std=c++17 -O1 -g -ftrivial-auto-var-init=pattern -I src \
  "$OUT/test_state_machine.cpp" "$OUT/test_domain_entities.cpp" \
  src/domain/domain.cpp src/common/common.cpp src/common/clock.cpp \
  src/common/crypto.cpp \
  -lgtest -lgtest_main -pthread -o "$B/unit_tests_poison" 2> /tmp/poison_build.log
echo "编译 exit=$?"
if [ $? -ne 0 ]; then head -20 /tmp/poison_build.log; fi

echo
echo "==== 运行（脏值模式）===="
"$B/unit_tests_poison" --gtest_color=no > /tmp/poison_run.log 2>&1
echo "运行 exit=$?"
grep -E "FAILED|PASSED|OK \]" /tmp/poison_run.log | head -12
