#!/bin/bash
# 在本地用与 ci.yml 完全相同的命令跑一遍，确保 Actions 一次通过
set -u
cd /lab4repo || exit 1
rm -rf build && mkdir -p build
FAIL=0

echo "==== 步骤3：编译主程序 ===="
g++ -std=c++17 -Wall -Wextra -O2 -I project/src \
  $(find project/src -name '*.cpp' | sort) \
  -pthread -o build/ticket 2> /tmp/ci_build.log
if [ $? -ne 0 ]; then echo "失败"; head -20 /tmp/ci_build.log; FAIL=1; else echo "通过"; fi

echo "==== 步骤4：项目自带测试 ===="
./build/ticket --test 2>&1 | tail -2 || FAIL=1

echo "==== 步骤5/6：单元测试 ===="
g++ -std=c++17 -O1 -g --coverage -I project/src \
  test/unit/test_state_machine.cpp test/unit/test_domain_entities.cpp \
  project/src/domain/domain.cpp project/src/common/common.cpp \
  project/src/common/clock.cpp project/src/common/crypto.cpp \
  -lgtest -lgtest_main -pthread -o build/unit_tests 2> /tmp/ci_unit.log
if [ $? -ne 0 ]; then echo "编译失败"; head -20 /tmp/ci_unit.log; FAIL=1; else
  ./build/unit_tests --gtest_color=no 2>&1 | tail -3
fi

echo "==== 步骤7：集成测试 ===="
g++ -std=c++17 -O1 -g -I project/src \
  test/integration/integration_test.cpp \
  $(find project/src -name '*.cpp' ! -name 'main.cpp' | sort) \
  -pthread -o build/integration_test 2> /tmp/ci_int.log
if [ $? -ne 0 ]; then echo "编译失败"; head -20 /tmp/ci_int.log; FAIL=1; else
  ./build/integration_test 2>&1 | tail -3
fi

echo "==== 步骤8：覆盖率 ===="
cd build && gcovr . --root .. --filter 'project/src/domain/domain\.cpp' \
  --txt --txt-metric line 2>/dev/null | tail -4
cd ..

echo
echo "本地 CI 预演结果：$([ $FAIL -eq 0 ] && echo 全绿 || echo 有失败)"