#!/bin/bash
# 诊断：ESBMC 是否遵守 __CPROVER_assume，并取全部性质的结论
set -u
ESBMC=/mnt/d/Deepseek/tools/esbmc/release/bin/esbmc
cd /lab4/test/formal || exit 1

echo "---- 全部性质（多性质模式）----"
"$ESBMC" capacity_invariant.c --unwind 1 --multi-property > /tmp/esbmc_multi.txt 2>&1
grep -E "PASSED|FAILED|NOT CHECKED|VERIFICATION" /tmp/esbmc_multi.txt

echo
echo "---- 假设是否生效的小模型 ----"
cat > /tmp/assume_test.c <<'EOF'
#include <assert.h>
int main(void) {
  int x = nondet_int();
  __CPROVER_assume(x >= 0 && x <= 100);
  assert(x >= 0 && x <= 100);
  return 0;
}
EOF
"$ESBMC" /tmp/assume_test.c --unwind 1 > /tmp/esbmc_assume.txt 2>&1
grep -E "PASSED|FAILED|VERIFICATION|error" /tmp/esbmc_assume.txt | head -5

echo
echo "---- 帮助里与 trace 有关的选项 ----"
"$ESBMC" --help > /tmp/esbmc_help.txt 2>&1
grep -i -E "trace|counter|witness|multi" /tmp/esbmc_help.txt | head -8
