#!/bin/bash
# 闈欐€佸垎鏋愶細cppcheck 瀵逛氦浠樻簮鐮佷笌妞嶅叆缂洪櫡鍓湰鍚勮窇涓€娆?set -u
OUT=/lab4/analyze/CppCheck
mkdir -p "$OUT"

echo "================ cppcheck 鐗堟湰 ================"
cppcheck --version

echo
echo "================ 1. 瀵?project 婧愮爜鎵弿 ================"
cd /lab4/project || exit 1
mapfile -t SRC < <(find src -name '*.cpp' | sort)
cppcheck --enable=warning,style,performance,portability \
  --inconclusive --std=c++17 --language=c++ -I src \
  --template='{file}:{line}: [{severity}/{id}] {message}' \
  "${SRC[@]}" 2>&1 | tee "$OUT/cppcheck_project.txt" | sed -n '1,60p'

echo
echo "================ 2. 瀵规鍏ョ己闄峰壇鏈壂鎻?================"
cd /planted/project || exit 1
mapfile -t SRC2 < <(find src -name '*.cpp' | sort)
cppcheck --enable=warning,style,performance,portability \
  --inconclusive --std=c++17 --language=c++ -I src \
  --template='{file}:{line}: [{severity}/{id}] {message}' \
  "${SRC2[@]}" 2>&1 | tee "$OUT/cppcheck_planted.txt" | sed -n '1,40p'

echo
echo "================ 3. 缁熻 ================"
for f in cppcheck_project.txt cppcheck_planted.txt; do
  printf '%-24s %s 鏉n' "$f" "$(grep -c '^src/' "$OUT/$f")"
done