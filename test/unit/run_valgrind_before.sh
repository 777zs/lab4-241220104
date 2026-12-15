#!/bin/bash
# 对照实验：撤掉 WaitlistQueue 构造函数，看 valgrind 是否报未初始化读取
set -u
W=/tmp/vg_ab
rm -rf "$W" && mkdir -p "$W"
cp -r /lab4/project/src "$W/src"
cp /lab4/test/unit/test_state_machine.cpp /lab4/test/unit/test_domain_entities.cpp "$W/"

# 撤掉构造函数声明与定义
sed -i '/WaitlistQueue();   \/\/ closed_/d' "$W/src/domain/domain.h"
sed -i '/^WaitlistQueue::WaitlistQueue() { closed_ = false; }$/d' "$W/src/domain/domain.cpp"

cd "$W" || exit 1
g++ -std=c++17 -O0 -g -I src \
  test_state_machine.cpp test_domain_entities.cpp \
  src/domain/domain.cpp src/common/common.cpp src/common/clock.cpp \
  src/common/crypto.cpp \
  -lgtest -lgtest_main -pthread -o unit_tests_old 2> /tmp/ab_build.log
echo "编译 exit=$?"

valgrind --track-origins=yes ./unit_tests_old --gtest_color=no > /tmp/ab_run.log 2>&1
echo "valgrind 退出码=$?"
echo "---- 关键输出 ----"
grep -E "Conditional jump|uninitialised|ERROR SUMMARY|FAILED" /tmp/ab_run.log | head -8
