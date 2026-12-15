#!/bin/bash
# 汇总 cppcheck 结果（ASCII only to avoid mojibake）
set -u
cd /lab4/analyze/CppCheck || exit 1
echo "== project: all lines =="
grep -c '^src/' cppcheck_project.txt
echo "== project: warning/error =="
grep -E '\[(error|warning)/' cppcheck_project.txt
echo
echo "== planted: all lines =="
grep -c '^src/' cppcheck_planted.txt
echo "== planted: warning/error =="
grep -E '\[(error|warning)/' cppcheck_planted.txt
echo
echo "== severity histogram (project) =="
grep '^src/' cppcheck_project.txt | sed -E 's/.*\[([a-z]+)\/.*/\1/' | sort | uniq -c
echo "== id histogram (project) =="
grep '^src/' cppcheck_project.txt | sed -E 's/.*\[[a-z]+\/([A-Za-z_0-9]+)\].*/\1/' | sort | uniq -c | sort -rn