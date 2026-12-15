#!/bin/bash
# 在干净副本上重放 CI 的六个步骤（不含 apt 安装），复现 CI 失败
set -u
SRC=/lab4repo
WORK=/tmp/ciclean
rm -rf "$WORK"
mkdir -p "$WORK"
cp -r "$SRC/project" "$WORK/project"
cp -r "$SRC/test" "$WORK/test"
rm -rf "$WORK/project/data" "$WORK/project/build" "$WORK/data"
cd "$WORK" || exit 1
mkdir -p build
echo "工作目录：$WORK（无 data/ 目录）"
ls

echo
echo "==== 步骤3：编译主程序 ===="
g++ -std=c++17 -Wall -Wextra -O2 -I project/src \
  $(find project/src -name '*.cpp' | sort) \
  -pthread -o build/ticket 2> /tmp/ci3.log
echo "exit=$?"
tail -3 /tmp/ci3.log

echo
echo "==== 步骤4：项目自带测试 ===="
./build/ticket --test > /tmp/ci4.log 2>&1
echo "exit=$?"
tail -6 /tmp/ci4.log

echo
echo "==== 步骤5：编译单元测试 ===="
g++ -std=c++17 -O1 -g --coverage -I project/src \
  test/unit/test_state_machine.cpp test/unit/test_domain_entities.cpp \
  project/src/domain/domain.cpp project/src/common/common.cpp \
  project/src/common/clock.cpp project/src/common/crypto.cpp \
  -lgtest -lgtest_main -pthread -o build/unit_tests 2> /tmp/ci5.log
echo "exit=$?"
tail -3 /tmp/ci5.log

echo
echo "==== 步骤6：运行单元测试 ===="
./build/unit_tests --gtest_color=no > /tmp/ci6.log 2>&1
echo "exit=$?"
tail -3 /tmp/ci6.log

echo
echo "==== 步骤7：编译并运行集成测试 ===="
g++ -std=c++17 -O1 -g -I project/src \
  test/integration/integration_test.cpp \
  $(find project/src -name '*.cpp' ! -name 'main.cpp' | sort) \
  -pthread -o build/integration_test 2> /tmp/ci7.log
echo "编译 exit=$?"
tail -3 /tmp/ci7.log
./build/integration_test > /tmp/ci7run.log 2>&1
echo "运行 exit=$?"
tail -6 /tmp/ci7run.log

echo
echo "==== 结论 ===="
grep -c "失败" /tmp/ci7run.log || true
