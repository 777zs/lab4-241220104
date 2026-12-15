// 形式化验证模型一：名额守恒与下限判定（对应 CapacityRule，domain.cpp L322-339）
// 取值范围用"提前返回"限定，CBMC 与 ESBMC 都能识别，不依赖各自的 assume 内建。
#include <assert.h>

// 与 CapacityRule::Residual 逐行对应
int Residual(int totalCount, int remainingCount, int confirmed,
             int pendingPay, int replacementPending) {
  return totalCount - (remainingCount + confirmed + pendingPay +
                       replacementPending);
}

// 与 CapacityRule::invariantHolds 对应
int invariantHolds(int totalCount, int remainingCount, int confirmed,
                   int pendingPay, int replacementPending) {
  return Residual(totalCount, remainingCount, confirmed, pendingPay,
                  replacementPending) == 0;
}

// 与 CapacityRule::checkLowerBound 对应
int checkLowerBound(int totalQuota, int effectiveOccupancy) {
  return totalQuota >= effectiveOccupancy;
}

int main(void) {
  // 实用范围：名额与各计数都在 [0, 10000]
  int total = nondet_int();
  int remaining = nondet_int();
  int confirmed = nondet_int();
  int pendingPay = nondet_int();
  int replacement = nondet_int();
  if (total < 0 || total > 10000) return 0;
  if (remaining < 0 || remaining > 10000) return 0;
  if (confirmed < 0 || confirmed > 10000) return 0;
  if (pendingPay < 0 || pendingPay > 10000) return 0;
  if (replacement < 0 || replacement > 10000) return 0;

  // 性质 1：残差落在 [-4*上限, 上限] 内，不溢出
  int r = Residual(total, remaining, confirmed, pendingPay, replacement);
  assert(r <= 10000);
  assert(r >= -40000);

  // 性质 2：守恒式成立时，剩余名额恰好等于总量减有效占用
  if (invariantHolds(total, remaining, confirmed, pendingPay, replacement)) {
    assert(remaining == total - confirmed - pendingPay - replacement);
  }

  // 性质 3：下限判定与"不超过总量"等价
  int quota = nondet_int();
  int occupancy = nondet_int();
  if (quota < 0 || quota > 10000) return 0;
  if (occupancy < 0 || occupancy > 10000) return 0;
  assert(checkLowerBound(quota, occupancy) == (quota >= occupancy));

  // 性质 4：调低名额时，只要不低于有效占用，有效占用仍在总名额之内
  if (checkLowerBound(quota, occupancy)) assert(occupancy <= quota);

  return 0;
}
