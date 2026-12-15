#!/bin/bash
# 收集 afl 发现的崩溃样本，并用植入了缺陷的程序复现。
set -u
DEST=/lab4/test/fuzz/crashes
SRC=/tmp/fuzz_out/default/crashes
BIN=/tmp/fuzz_build/fuzz_checkin

rm -rf "$DEST"
mkdir -p "$DEST"
n=0
for f in "$SRC"/id:*; do
  [ -e "$f" ] || continue
  n=$((n+1))
  cp "$f" "$DEST/crash_$n.bin"
done
echo "复制了 $n 个崩溃样本到 test/fuzz/crashes/"

echo
echo "================ 样本内容 ================"
for f in "$DEST"/crash_*.bin; do
  size=$(stat -c%s "$f")
  hex=$(xxd -p "$f" | head -c 60)
  text=$(cat "$f" | tr -d '\0' | head -c 40)
  echo "$(basename "$f")  ${size} 字节  hex=${hex}  文本=[${text}]"
done

echo
echo "================ 复现（最小样本） ================"
small=$(ls -S "$DEST"/crash_*.bin | tail -1)
echo "使用：$(basename "$small")  内容=[$(cat "$small")]"
cp "$small" /tmp/crash_input
set +e
"$BIN" /tmp/crash_input
code=$?
echo "退出码：$code（6=SIGABRT，134=128+6）"
