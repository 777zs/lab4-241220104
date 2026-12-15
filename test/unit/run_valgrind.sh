#!/bin/bash
# 用 valgrind 检查单元测试是否存在未初始化读取
set -u
cd /lab4/project || exit 1
OUT=/lab4/test/unit
B=/tmp/vg_build
rm -rf "$B" && mkdir -p "$B"

g++ -std=c++17 -O0 -g -I src \
  "$OUT/test_state_machine.cpp" "$OUT/test_domain_entities.cpp" \
  src/domain/domain.cpp src/common/common.cpp src/common/clock.cpp \
  src/common/crypto.cpp \
  -lgtest -lgtest_main -pthread -o "$B/unit_tests_vg" 2> /tmp/vg_build.log
echo "编译 exit=$?"

valgrind --error-exitcode=99 --track-origins=yes \
  "$B/unit_tests_vg" --gtest_color=no > /tmp/vg_run.log 2>&1
echo "valgrind exit=$?"
echo "---- 未初始化读取统计 ----"
grep -E "Conditional jump|uninitialised|ERROR SUMMARY" /tmp/vg_run.log | head -10
