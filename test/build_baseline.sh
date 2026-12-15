#!/bin/bash
# 实验四：基线编译与冒烟
set -u
cd /lab4/project || exit 1
mkdir -p /tmp/b4
mapfile -t SRC < <(find src -name '*.cpp' | sort)
echo "源文件数：${#SRC[@]}"
g++ -std=c++17 -Wall -Wextra -O2 -I src "${SRC[@]}" -o /tmp/b4/ticket
echo "编译退出码：$?"
ls -l /tmp/b4/ticket | awk '{print $5 " bytes"}'
/tmp/b4/ticket --test 2>&1 | tail -3