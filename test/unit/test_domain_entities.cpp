// 单元测试：领域层实体与账号锁定、候补队列。
// 与 test_state_machine.cpp 合起来覆盖 domain/domain.cpp。
#include <gtest/gtest.h>

#include <string>

#include "common/clock.h"
#include "common/common.h"
#include "common/crypto.h"
#include "domain/domain.h"

// ---------------- Account：口令与失败锁定（REQ-028） ----------------

TEST(Account, DefaultConstructionSetsRoleAndFlags) {
  Account a;
  EXPECT_EQ(0, a.accountId);
  EXPECT_EQ(ROLE_PARTICIPANT, a.role);
  EXPECT_EQ(0, a.failedAttempts);
  EXPECT_EQ(0, a.lockedUntil);
  EXPECT_TRUE(a.enabled);
}

TEST(Account, ParameterizedConstructionCopiesIdentity) {
  Account a(3001, "13800000001", "张士博", ROLE_ORGANIZER);
  EXPECT_EQ(3001, a.accountId);
  EXPECT_EQ("13800000001", a.phone);
  EXPECT_EQ("张士博", a.displayName);
  EXPECT_EQ(ROLE_ORGANIZER, a.role);
}

TEST(Account, VerifyPasswordFailsWithoutStoredHash) {
  Account a;
  EXPECT_FALSE(a.verifyPassword("anything"));
}

TEST(Account, VerifyPasswordAcceptsMatchingSecret) {
  Account a;
  a.passwordSalt = crypto::MakeSalt();
  a.SetPasswordHash(crypto::HashPassword("adm123456", a.passwordSalt));
  EXPECT_TRUE(a.verifyPassword("adm123456"));
  EXPECT_FALSE(a.verifyPassword("adm123457"));
}

TEST(Account, FifthFailureTriggersLock) {
  Account a;
  for (int i = 1; i < limits::kMaxLoginFailures; ++i) {
    EXPECT_FALSE(a.OnLoginFailed());   // 前四次只累计，不锁定
  }
  EXPECT_TRUE(a.OnLoginFailed());      // 第五次触发锁定
  EXPECT_EQ(limits::kMaxLoginFailures, a.failedAttempts);
  int64_t now = ServerClock::Instance().Now();
  EXPECT_TRUE(a.IsLocked(now));
  int left = a.LockRemainingMinutes(now);
  EXPECT_GT(left, 0);
  EXPECT_LE(left, limits::kLockMinutes);
}

TEST(Account, LockExpiresAfterLockWindow) {
  Account a;
  for (int i = 0; i < limits::kMaxLoginFailures; ++i) a.OnLoginFailed();
  int64_t later = ServerClock::Instance().Now() +
                  (limits::kLockMinutes + 1) * ServerClock::kMinute;
  EXPECT_FALSE(a.IsLocked(later));
  EXPECT_EQ(0, a.LockRemainingMinutes(later));
}

TEST(Account, SuccessfulLoginClearsCounters) {
  Account a;
  a.OnLoginFailed();
  a.OnLoginSucceeded();
  EXPECT_EQ(0, a.failedAttempts);
  EXPECT_EQ(0, a.lockedUntil);
}

TEST(Account, UnlockClearsLockImmediately) {
  Account a;
  for (int i = 0; i < limits::kMaxLoginFailures; ++i) a.OnLoginFailed();
  a.Unlock();
  EXPECT_FALSE(a.IsLocked(ServerClock::Instance().Now()));
  EXPECT_EQ(0, a.failedAttempts);
}

// ---------------- 四类角色 ----------------

TEST(Roles, DefaultConstructorsSetRole) {
  Participant p;
  Organizer o;
  TicketChecker c;
  Admin m;
  EXPECT_EQ(ROLE_PARTICIPANT, p.role);
  EXPECT_EQ(ROLE_ORGANIZER, o.role);
  EXPECT_EQ(ROLE_TICKET_CHECKER, c.role);
  EXPECT_EQ(ROLE_ADMIN, m.role);
  EXPECT_EQ(QUAL_NOT_SUBMITTED, o.qualification);
}

TEST(Roles, OrganizerCanCreateOnlyWhenApproved) {
  Organizer o;
  EXPECT_FALSE(o.canCreateActivity());
  o.qualification = QUAL_APPROVED;
  EXPECT_TRUE(o.canCreateActivity());
}

TEST(Roles, CheckerCarriesAuthorizedActivity) {
  TicketChecker c(4001, "13700000001", "孙悦", 5001);
  EXPECT_EQ(5001, c.authorizedActivityId);
  EXPECT_EQ(ROLE_TICKET_CHECKER, c.role);
}

// ---------------- TicketType 与 ActivitySession ----------------

TEST(TicketType, SoldOutAndSaleStateFollowCounters) {
  TicketType t(7001, 6001, "普通席", 30, 0, 2, true);
  t.activityId = 5001;
  t.remainingCount = 0;
  t.stopped = false;
  EXPECT_TRUE(t.isSoldOut());
  EXPECT_TRUE(t.saleOpen());
  t.remainingCount = 3;
  EXPECT_FALSE(t.isSoldOut());
  t.stopped = true;
  EXPECT_FALSE(t.saleOpen());
}

TEST(TicketType, OccupancyAndWaitlistAreReadable) {
  TicketType t;
  t.SetEffectiveOccupancy(27);
  t.SetWaitlistCount(5);
  EXPECT_EQ(27, t.effectiveOccupancy());
  EXPECT_EQ(5, t.waitlistCount());
}

TEST(ActivitySession, ParameterizedConstructionCopiesSchedule) {
  ActivitySession s(6001, 5001, 1, 1732000000, 1732003600, "恩玲剧场");
  EXPECT_EQ(6001, s.sessionId);
  EXPECT_EQ(5001, s.activityId);
  EXPECT_EQ(1, s.seqNo);
  EXPECT_EQ(1732000000, s.beginTime);
  EXPECT_EQ("恩玲剧场", s.venue);
}

// ---------------- Activity：送审与报名窗口（REQ-004、010） ----------------

TEST(Activity, DraftCanBeSubmittedWithValidSchedule) {
  Activity a(5001, 2001, "露天电影", "演出", "摄影社", "仙林",
             1732000000, 1732100000);
  EXPECT_EQ(ACT_DRAFT, a.status);
  Result r = a.submitReview();
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(ACT_PENDING_REVIEW, a.status);
}

TEST(Activity, SubmitRejectedWhenScheduleIncomplete) {
  Activity a(5001, 2001, "露天电影", "演出", "摄影社", "仙林", 100, 100);
  Result r = a.submitReview();
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_FIELD_INVALID, r.code);
  EXPECT_EQ(ACT_DRAFT, a.status);
}

TEST(Activity, SubmitRejectedWhenNotDraft) {
  Activity a;
  a.status = ACT_PUBLISHED;
  a.enrollEndTime = a.enrollStartTime + 100;
  Result r = a.submitReview();
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_STATE_FORBIDDEN, r.code);
}

TEST(Activity, EnrollWindowIsHalfOpen) {
  Activity a;
  a.enrollStartTime = 1000;
  a.enrollEndTime = 2000;
  EXPECT_FALSE(a.enrollOpen(999));
  EXPECT_TRUE(a.enrollOpen(1000));
  EXPECT_TRUE(a.enrollOpen(1999));
  EXPECT_FALSE(a.enrollOpen(2000));
}

TEST(Activity, CanEnrollNeedsPublishedStateAndOpenWindow) {
  Activity a;
  a.enrollStartTime = 1000;
  a.enrollEndTime = 2000;
  a.status = ACT_ENROLLING;
  EXPECT_TRUE(a.canEnroll(1500));
  a.status = ACT_DRAFT;
  EXPECT_FALSE(a.canEnroll(1500));
  a.status = ACT_ENROLLING;
  EXPECT_FALSE(a.canEnroll(3000));
}

// ---------------- Enrollment：状态判定与取消入口 ----------------

TEST(Enrollment, DefaultValuesMatchDesign) {
  Enrollment e;
  EXPECT_EQ(ENR_CONFIRMED, e.status);
  EXPECT_EQ(1, e.quantity);
  EXPECT_EQ(0, e.checkinTime);
  EXPECT_EQ(0, e.overdueTimes);
}

TEST(Enrollment, OccupiesQuotaCoversFiveStates) {
  Enrollment e;
  EnrollmentStatus states[] = {ENR_CONFIRMED, ENR_PENDING_PAYMENT,
                               ENR_REPLACEMENT_PENDING, ENR_CHECKED_IN,
                               ENR_ABSENT};
  for (int i = 0; i < 5; ++i) {
    e.status = states[i];
    EXPECT_TRUE(e.occupiesQuota());
  }
  e.status = ENR_WAITLISTED;
  EXPECT_FALSE(e.occupiesQuota());
  e.status = ENR_CANCELED;
  EXPECT_FALSE(e.occupiesQuota());
}

TEST(Enrollment, ClosedAndActiveFlags) {
  Enrollment e;
  e.status = ENR_CANCELED;
  EXPECT_TRUE(e.isClosed());
  e.status = ENR_REFUNDED;
  EXPECT_TRUE(e.isClosed());
  e.status = ENR_WAITLIST_CLOSED;
  EXPECT_TRUE(e.isClosed());
  e.status = ENR_CHECKED_IN;
  EXPECT_FALSE(e.isClosed());
  EXPECT_TRUE(e.active());
  e.status = ENR_PENDING_PAYMENT;
  EXPECT_FALSE(e.active());
}

TEST(Enrollment, CancelAllowedBeforeDeadline) {
  Enrollment e;
  e.status = ENR_CONFIRMED;
  Result r = e.requestCancel(1000, 2000);
  EXPECT_TRUE(r.ok);
}

TEST(Enrollment, CancelRejectedAfterDeadline) {
  Enrollment e;
  e.status = ENR_CONFIRMED;
  Result r = e.requestCancel(2000, 2000);
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(REJECT_DEADLINE_PASSED, r.code);
}

TEST(Enrollment, CancelRejectedForCheckedInAndTerminalStates) {
  Enrollment e;
  e.status = ENR_CHECKED_IN;
  EXPECT_FALSE(e.requestCancel(1000, 2000).ok);
  e.status = ENR_CANCELED;
  EXPECT_FALSE(e.requestCancel(1000, 2000).ok);
  e.status = ENR_REFUNDED;
  EXPECT_FALSE(e.requestCancel(1000, 2000).ok);
}

// ---------------- WaitlistQueue：候补队列（REQ-009、021） ----------------

TEST(WaitlistQueue, EnqueueReturnsPositionAndMarksWaitlisted) {
  WaitlistQueue q;
  Enrollment a;
  a.enrollNo = "E-1001";
  Enrollment b;
  b.enrollNo = "E-1002";
  EXPECT_EQ(1, q.enqueue(&a));
  EXPECT_EQ(2, q.enqueue(&b));
  EXPECT_EQ(ENR_WAITLISTED, a.status);
  EXPECT_EQ("E-1001", q.head());
  EXPECT_EQ(static_cast<size_t>(2), q.size());
  EXPECT_EQ(1, q.PositionOf("E-1001"));
  EXPECT_EQ(2, q.PositionOf("E-1002"));
  EXPECT_EQ(0, q.PositionOf("E-9999"));
}

TEST(WaitlistQueue, HeadOfEmptyQueueIsEmptyString) {
  WaitlistQueue q;
  EXPECT_EQ("", q.head());
}

TEST(WaitlistQueue, RemoveLeavesOtherPositionsIntact) {
  WaitlistQueue q;
  Enrollment a;
  a.enrollNo = "E-1001";
  Enrollment b;
  b.enrollNo = "E-1002";
  q.enqueue(&a);
  q.enqueue(&b);
  q.remove("E-1001");
  EXPECT_EQ(static_cast<size_t>(1), q.size());
  EXPECT_EQ("E-1002", q.head());
  q.remove("E-4040");   // 不存在的编号不改变队列
  EXPECT_EQ(static_cast<size_t>(1), q.size());
}

TEST(WaitlistQueue, BlockedParticipantsAreTracked) {
  WaitlistQueue q;
  EXPECT_FALSE(q.Blocked(3011));
  q.Block(3011);
  q.Block(3011);        // 重复登记只保留一条
  EXPECT_TRUE(q.Blocked(3011));
  q.ResetBlock(3011);
  EXPECT_FALSE(q.Blocked(3011));
  q.ResetBlock(4040);   // 未登记的编号无副作用
  EXPECT_FALSE(q.Blocked(4040));
}

TEST(WaitlistQueue, CloseIsStickyAndLoadKeepsOrder) {
  WaitlistQueue q;
  EXPECT_FALSE(q.closed());
  q.orderForLoad("E-1003");
  q.orderForLoad("E-1004");
  EXPECT_EQ(1, q.PositionOf("E-1003"));
  q.close();
  EXPECT_TRUE(q.closed());
}

// ---------------- 审批类记录：默认构造函数 ----------------

TEST(ReviewRecords, DefaultConstructorsZeroIdentifiers) {
  RevokeRequest r;
  EXPECT_EQ(0, r.id);
  EXPECT_FALSE(r.executed);
  EXPECT_EQ(0, r.applyTime);
  ExtensionRequest x;
  EXPECT_EQ(0, x.id);
  EXPECT_EQ(REVIEW_REJECTED, x.result);
  KeyInfoChange k;
  EXPECT_TRUE(k.critical);
  QualificationReview q;
  EXPECT_EQ(0, q.organizerId);
  RefundRecord f;
  EXPECT_EQ(0, f.id);
  ExportSnapshot s;
  EXPECT_TRUE(s.snapshotId.empty());
  EXPECT_EQ(0, s.rowCount);
  Notice n;
  EXPECT_EQ(0, n.noticeId);
  LogEntry l;
  EXPECT_EQ(0, l.logId);
}
