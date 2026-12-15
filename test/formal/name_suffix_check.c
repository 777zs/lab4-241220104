// 形式化验证模型二：姓名后四位匹配的取子串边界
// 对应 CheckinService::verify 的 else 分支
//   修复前：hits = MatchByNameSuffix(key.substr(key.size() - 4));
//   修复后：先判断长度再取后四位
// 用 CBMC 检验下标计算不越界。
#include <assert.h>
#include <stddef.h>

#define MAXLEN 16

// 修复前的取子串下标：长度不足 4 时 size_t 下溢
size_t buggyPos(const char* key, size_t len) {
  (void)key;
  return len - 4;
}

// 修复后的下标：不足 4 位取 0（即整串参与匹配）
size_t fixedPos(const char* key, size_t len) {
  (void)key;
  return len < 4 ? 0 : len - 4;
}

int main(void) {
  char key[MAXLEN];
  size_t len = nondet_size_t();
  __CPROVER_assume(len <= MAXLEN);

  // 性质 1：修复后的下标一定落在 [0, len] 内，可以安全交给 substr
  size_t pos = fixedPos(key, len);
  assert(pos <= len);

  // 性质 2：修复前的下标在 len < 4 时越过字符串起点
  //         反例即模糊测试复现出的 out_of_range
  size_t bad = buggyPos(key, len);
  assert(bad <= len);

  return 0;
}
