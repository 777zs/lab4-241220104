// 单元测试：报名状态流转（实验二表 6）与名额守恒规则。
// 被测单元：domain/domain.cpp 中的 EnrollmentStateMachine 与 CapacityRule。
// 测试框架：GoogleTest 1.14（Ubuntu 24.04 自带源码包）。
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "common/common.h"
#include "domain/domain.h"

namespace {

// 与 domain.cpp 内部触发器常量保持一致的五个角色名
const char* kParticipant = "参与者";
const char* kOrganizer = "组织者";
const char* kChecker = "检票人员";
const char* kAdmin = "管理员";
const char* kJob = "定时任务";
const char* kSystem = "系统";

// 造一条处于指定状态的报名记录
Enrollment MakeEnrollment(EnrollmentStatus status) {
  Enrollment e;
  e.enrollNo = "E-1020";
  e.status = status;
  e.checkinTime = 0;
  e.checkinOperatorId = 0;
  e.cancelTime = 0;
  e.notifyTime = 0;
  return e;
}

// 判定 from -> to 是否落在允许清单里（不看触发者）
bool InAllowedList(const EnrollmentStateMachine& sm, EnrollmentStatus from,
                   EnrollmentStatus to) {
  std::vector<EnrollmentStatus> targets = sm.AllowedTargets(from);
  for (size_t i = 0; i < targets.size(); ++i) {
    if (targets[i] == to) return true;
  }
  return false;
}

}  // namespace

// ---------------- CapacityRule：名额守恒 ----------------

TEST(CapacityRule, BalancedCounterHasZeroResidual) {
  // 总数 = 剩余 + 已确认 + 待支付 + 递补待确认
  EXPECT_EQ(0, CapacityRule::Residual(100, 70, 20, 8, 2));
  EXPECT_TRUE(CapacityRule::invariantHolds(100, 70, 20, 8, 2));
}

TEST(CapacityRule, OverDeductedCounterHasPositiveResidual) {
  // 剩余被多扣了 1，残差为正
  EXPECT_EQ(1, CapacityRule::Residual(100, 69, 20, 8, 2));
  EXPECT_FALSE(CapacityRule::invariantHolds(100, 69, 20, 8, 2));
}

TEST(CapacityRule, UnderReleasedCounterHasNegativeResidual) {
  // 归还多了 1，残差为负
  EXPECT_EQ(-1, CapacityRule::Residual(100, 71, 20, 8, 2));
  EXPECT_FALSE(CapacityRule::invariantHolds(100, 71, 20, 8, 2));
}

TEST(CapacityRule, ZeroQuotaIsBalancedWhenNothingOccupied) {
  EXPECT_TRUE(CapacityRule::invariantHolds(0, 0, 0, 0, 0));
}

TEST(CapacityRule, LowerBoundAcceptsEqualAndHigherQuota) {
  EXPECT_TRUE(CapacityRule::checkLowerBound(20, 20));
  EXPECT_TRUE(CapacityRule::checkLowerBound(21, 20));
}

TEST(CapacityRule, LowerBoundRejectsQuotaBelowOccupancy) {
  EXPECT_FALSE(CapacityRule::checkLowerBound(19, 20));
  EXPECT_FALSE(CapacityRule::checkLowerBound(0, 1));
}

TEST(CapacityRule, DescribeBoundListsEveryComponent) {
  std::string text = CapacityRule::DescribeBound(70, 20, 8, 2);
  // 有效占用 30 人，三个分量与剩余都要出现在文案里
  EXPECT_NE(std::string::npos, text.find("30"));
  EXPECT_NE(std::string::npos, text.find("20"));
  EXPECT_NE(std::string::npos, text.find("70"));
}

// ---------------- AllowedTargets：允许清单 ----------------

TEST(StateMachine, ConfirmedHasFourTargets) {
  EnrollmentStateMachine sm;
  EXPECT_EQ(static_cast<size_t>(4), sm.AllowedTargets(ENR_CONFIRMED).size());
  EXPECT_TRUE(InAllowedList(sm, ENR_CONFIRMED, ENR_CHECKED_IN));
  EXPECT_TRUE(InAllowedList(sm, ENR_CONFIRMED, ENR_CANCELED));
  EXPECT_TRUE(InAllowedList(sm, ENR_CONFIRMED, ENR_ABSENT));
  EXPECT_TRUE(InAllowedList(sm, ENR_CONFIRMED, ENR_REFUNDED));
  EXPECT_FALSE(InAllowedList(sm, ENR_CONFIRMED, ENR_WAITLISTED));
}

TEST(StateMachine, PendingPaymentHasThreeTargets) {
  EnrollmentStateMachine sm;
  EXPECT_EQ(static_cast<size_t>(3),
            sm.AllowedTargets(ENR_PENDING_PAYMENT).size());
  EXPECT_TRUE(InAllowedList(sm, ENR_PENDING_PAYMENT, ENR_CONFIRMED));
  EXPECT_TRUE(InAllowedList(sm, ENR_PENDING_PAYMENT, ENR_CANCELED));
  EXPECT_TRUE(InAllowedList(sm, ENR_PENDING_PAYMENT, ENR_REFUNDED));
  EXPECT_FALSE(InAllowedList(sm, ENR_PENDING_PAYMENT, ENR_CHECKED_IN));
}

TEST(StateMachine, WaitlistedHasThreeTargets) {
  EnrollmentStateMachine sm;
  EXPECT_EQ(static_cast<size_t>(3), sm.AllowedTargets(ENR_WAITLISTED).size());
  EXPECT_TRUE(InAllowedList(sm, ENR_WAITLISTED, ENR_REPLACEMENT_PENDING));
  EXPECT_TRUE(InAllowedList(sm, ENR_WAITLISTED, ENR_CANCELED));
  EXPECT_TRUE(InAllowedList(sm, ENR_WAITLISTED, ENR_WAITLIST_CLOSED));
}

TEST(StateMachine, TerminalStatesHaveNoTargets) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.AllowedTargets(ENR_REFUNDED).empty());
  EXPECT_TRUE(sm.AllowedTargets(ENR_WAITLIST_CLOSED).empty());
}

// ---------------- IsForbidden：状态图上的禁止边 ----------------

TEST(StateMachine, ForbiddenEdgesAreMarked) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.IsForbidden(ENR_CHECKED_IN, ENR_PENDING_PAYMENT));
  EXPECT_TRUE(sm.IsForbidden(ENR_ABSENT, ENR_CHECKED_IN));
  EXPECT_TRUE(sm.IsForbidden(ENR_CANCELED, ENR_CONFIRMED));
  EXPECT_TRUE(sm.IsForbidden(ENR_CANCELED, ENR_CHECKED_IN));
  EXPECT_TRUE(sm.IsForbidden(ENR_REFUNDED, ENR_CONFIRMED));
  EXPECT_TRUE(sm.IsForbidden(ENR_WAITLISTED, ENR_CHECKED_IN));
  EXPECT_TRUE(sm.IsForbidden(ENR_CONFIRMED, ENR_WAITLISTED));
  EXPECT_TRUE(sm.IsForbidden(ENR_WAITLIST_CLOSED, ENR_CONFIRMED));
}

TEST(StateMachine, AllowedEdgesAreNotForbidden) {
  EnrollmentStateMachine sm;
  EXPECT_FALSE(sm.IsForbidden(ENR_CONFIRMED, ENR_CHECKED_IN));
  EXPECT_FALSE(sm.IsForbidden(ENR_PENDING_PAYMENT, ENR_CONFIRMED));
  EXPECT_FALSE(sm.IsForbidden(ENR_CHECKED_IN, ENR_CONFIRMED));
}

// ---------------- Check：允许清单 + 触发者 ----------------

TEST(StateMachine, PendingToConfirmedNeedsOrganizerOrAdmin) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.Check(ENR_PENDING_PAYMENT, ENR_CONFIRMED, kOrganizer).ok);
  EXPECT_TRUE(sm.Check(ENR_PENDING_PAYMENT, ENR_CONFIRMED, kAdmin).ok);
  Result r = sm.Check(ENR_PENDING_PAYMENT, ENR_CONFIRMED, kParticipant);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_NOT_AUTHORIZED, r.code);
}

TEST(StateMachine, CheckinNeedsCheckerOrAdmin) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.Check(ENR_CONFIRMED, ENR_CHECKED_IN, kChecker).ok);
  EXPECT_TRUE(sm.Check(ENR_CONFIRMED, ENR_CHECKED_IN, kAdmin).ok);
  EXPECT_FALSE(sm.Check(ENR_CONFIRMED, ENR_CHECKED_IN, kParticipant).ok);
  EXPECT_FALSE(sm.Check(ENR_CONFIRMED, ENR_CHECKED_IN, kOrganizer).ok);
}

TEST(StateMachine, UndoCheckinIsAdminOnly) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.Check(ENR_CHECKED_IN, ENR_CONFIRMED, kAdmin).ok);
  Result r = sm.Check(ENR_CHECKED_IN, ENR_CONFIRMED, kChecker);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_NOT_AUTHORIZED, r.code);
}

TEST(StateMachine, AbsentMarkedByJobOrAdminOnly) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.Check(ENR_CONFIRMED, ENR_ABSENT, kJob).ok);
  EXPECT_TRUE(sm.Check(ENR_CONFIRMED, ENR_ABSENT, kAdmin).ok);
  EXPECT_FALSE(sm.Check(ENR_CONFIRMED, ENR_ABSENT, kParticipant).ok);
}

TEST(StateMachine, ReplacementConfirmedByParticipantOnly) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(
      sm.Check(ENR_REPLACEMENT_PENDING, ENR_CONFIRMED, kParticipant).ok);
  EXPECT_TRUE(
      sm.Check(ENR_REPLACEMENT_PENDING, ENR_PENDING_PAYMENT, kParticipant).ok);
  EXPECT_FALSE(
      sm.Check(ENR_REPLACEMENT_PENDING, ENR_CONFIRMED, kOrganizer).ok);
}

TEST(StateMachine, ReplacementAbandonedByParticipantOrSystem) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(
      sm.Check(ENR_REPLACEMENT_PENDING, ENR_CANCELED, kParticipant).ok);
  EXPECT_TRUE(sm.Check(ENR_REPLACEMENT_PENDING, ENR_CANCELED, kSystem).ok);
  EXPECT_TRUE(sm.Check(ENR_REPLACEMENT_PENDING, ENR_CANCELED, kJob).ok);
  EXPECT_FALSE(sm.Check(ENR_REPLACEMENT_PENDING, ENR_CANCELED, kAdmin).ok);
}

TEST(StateMachine, PromotionTriggeredByJobOrSystemOnly) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.Check(ENR_WAITLISTED, ENR_REPLACEMENT_PENDING, kJob).ok);
  EXPECT_TRUE(sm.Check(ENR_WAITLISTED, ENR_REPLACEMENT_PENDING, kSystem).ok);
  EXPECT_FALSE(
      sm.Check(ENR_WAITLISTED, ENR_REPLACEMENT_PENDING, kParticipant).ok);
}

TEST(StateMachine, WaitlistClosedByJobOrSystemOnly) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.Check(ENR_WAITLISTED, ENR_WAITLIST_CLOSED, kJob).ok);
  EXPECT_FALSE(sm.Check(ENR_WAITLISTED, ENR_WAITLIST_CLOSED, kAdmin).ok);
}

TEST(StateMachine, RefundMarkedByOrganizerOrAdminOnly) {
  EnrollmentStateMachine sm;
  EXPECT_TRUE(sm.Check(ENR_CONFIRMED, ENR_REFUNDED, kOrganizer).ok);
  EXPECT_TRUE(sm.Check(ENR_CONFIRMED, ENR_REFUNDED, kAdmin).ok);
  EXPECT_FALSE(sm.Check(ENR_CONFIRMED, ENR_REFUNDED, kParticipant).ok);
}

TEST(StateMachine, SameStateIsRejected) {
  EnrollmentStateMachine sm;
  Result r = sm.Check(ENR_CONFIRMED, ENR_CONFIRMED, kAdmin);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_STATE_FORBIDDEN, r.code);
}

TEST(StateMachine, ForbiddenEdgeIsRejectedBeforeActorCheck) {
  EnrollmentStateMachine sm;
  Result r = sm.Check(ENR_CHECKED_IN, ENR_PENDING_PAYMENT, kAdmin);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_STATE_FORBIDDEN, r.code);
}

TEST(StateMachine, EdgeOutsideListIsRejected) {
  EnrollmentStateMachine sm;
  // 边界值：待支付不能直接跳到已签到
  Result r = sm.Check(ENR_PENDING_PAYMENT, ENR_CHECKED_IN, kAdmin);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_STATE_FORBIDDEN, r.code);
}

TEST(StateMachine, StateWithoutOutgoingEdgesIsRejected) {
  EnrollmentStateMachine sm;
  // 已退款不在允许清单的键里，任何目标都拒绝
  Result r = sm.Check(ENR_REFUNDED, ENR_CANCELED, kAdmin);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_STATE_FORBIDDEN, r.code);
}

// ---------------- Apply：状态迁移的副作用 ----------------

TEST(StateMachine, ApplyCheckinStampsTimeAndOperator) {
  EnrollmentStateMachine sm;
  Enrollment e = MakeEnrollment(ENR_CONFIRMED);
  Result r = sm.Apply(&e, ENR_CHECKED_IN, kChecker, 4001, 1700000000);
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(ENR_CHECKED_IN, e.status);
  EXPECT_EQ(1700000000, e.checkinTime);
  EXPECT_EQ(4001, e.checkinOperatorId);
  EXPECT_EQ("E-1020", r.refId);
}

TEST(StateMachine, ApplyUndoCheckinClearsStamp) {
  EnrollmentStateMachine sm;
  Enrollment e = MakeEnrollment(ENR_CHECKED_IN);
  e.checkinTime = 1700000000;
  e.checkinOperatorId = 4001;
  Result r = sm.Apply(&e, ENR_CONFIRMED, kAdmin, 2001, 1700000100);
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(ENR_CONFIRMED, e.status);
  EXPECT_EQ(0, e.checkinTime);
  EXPECT_EQ(0, e.checkinOperatorId);
}

TEST(StateMachine, ApplyCancelStampsCancelTime) {
  EnrollmentStateMachine sm;
  Enrollment e = MakeEnrollment(ENR_CONFIRMED);
  Result r = sm.Apply(&e, ENR_CANCELED, kParticipant, 3011, 1700000200);
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(ENR_CANCELED, e.status);
  EXPECT_EQ(1700000200, e.cancelTime);
}

TEST(StateMachine, ApplyPromotionStampsNotifyTime) {
  EnrollmentStateMachine sm;
  Enrollment e = MakeEnrollment(ENR_WAITLISTED);
  Result r = sm.Apply(&e, ENR_REPLACEMENT_PENDING, kJob, 0, 1700000300);
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(ENR_REPLACEMENT_PENDING, e.status);
  EXPECT_EQ(1700000300, e.notifyTime);
}

TEST(StateMachine, ApplyReplacementConfirmClearsNotifyTime) {
  EnrollmentStateMachine sm;
  Enrollment e = MakeEnrollment(ENR_REPLACEMENT_PENDING);
  e.notifyTime = 1700000300;
  Result r = sm.Apply(&e, ENR_CONFIRMED, kParticipant, 3011, 1700000400);
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(ENR_CONFIRMED, e.status);
  EXPECT_EQ(0, e.notifyTime);
}

TEST(StateMachine, ApplyRejectedKeepsStatusUnchanged) {
  EnrollmentStateMachine sm;
  Enrollment e = MakeEnrollment(ENR_CONFIRMED);
  Result r = sm.Apply(&e, ENR_WAITLISTED, kParticipant, 3011, 1700000500);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(ENR_CONFIRMED, e.status);
}
