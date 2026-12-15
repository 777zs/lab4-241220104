// 形式化验证模型二：姓名后四位匹配的取子串边界
// 对应 CheckinService::verify 的 else 分支
//   修复前：hits = MatchByNameSuffix(key.substr(key.size() - 4));
//   修复后：先判断长度，长度不足时整串参与匹配
// 取值范围用"提前返回"限定，CBMC 与 ESBMC 语义一致。
#include <assert.h>
#include <stddef.h>

#define MAXLEN 16

// 修复前的取子串下标：长度不足 4 时 size_t 下溢
size_t buggyPos(size_t len) { return len - 4; }

// 修复后的下标：不足 4 位取 0（即整串参与匹配）
size_t fixedPos(size_t len) { return len < 4 ? 0 : len - 4; }

int main(void) {
  size_t len = nondet_size_t();
  if (len > MAXLEN) return 0;

  // 性质 1：修复后的下标一定落在 [0, len] 内，可以安全交给 substr
  size_t pos = fixedPos(len);
  assert(pos <= len);

  // 性质 2：修复前的下标在 len < 4 时越过字符串起点
  //         反例即模糊测试复现出的 out_of_range
  size_t bad = buggyPos(len);
  assert(bad <= len);

  return 0;
}
