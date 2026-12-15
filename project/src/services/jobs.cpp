// 定时任务（M11）与组装根的实现。
// 三个周期动作都以服务器时间判定：截止关闭候补、递补
// 超时顺延、签到窗口后标缺席。
#include <cstdint>
#include <algorithm>
#include <sstream>
#include <vector>

#include "common/clock.h"
#include "infra/store.h"
#include "services/app.h"

namespace {

const char* kActorJob = "定时任务";
const char* kActorSystem = "系统";

}  // namespace

WaitlistPromotionJob::WaitlistPromotionJob(Repository* repo,
                                           CapacityService* capacity,
                                           NotificationService* notify,
                                           AuditLogService* audit)
    : repo_(repo), capacity_(capacity), notify_(notify), audit_(audit) {}

int WaitlistPromotionJob::onQuotaReleased(int64_t ticketTypeId) {
  std::lock_guard<std::mutex> guard(repo_->LockFor(ticketTypeId));
  return capacity_->tryPromote(ticketTypeId, 1);
}

int WaitlistPromotionJob::onDeadlinePassed(int64_t activityId) {
  Activity* a = repo_->FindActivity(activityId);
  if (a == NULL) return 0;
  int64_t now = ServerClock::Instance().Now();
  if (now < a->enrollEndTime) return 0;
  if (a->status == ACT_ENROLL_CLOSED || a->status == ACT_FINISHED ||
      a->status == ACT_CANCELED) {
    return 0;
  }
  int closed = 0;
  std::vector<TicketType> tickets = repo_->TicketTypesOfActivity(activityId);
  for (size_t i = 0; i < tickets.size(); ++i) {
    const int64_t tid = tickets[i].ticketTypeId;
    std::lock_guard<std::mutex> guard(repo_->LockFor(tid));
    WaitlistQueue& q = repo_->QueueOf(tid);
    q.close();   // REQ-009：截止后队列不再进入新人
    std::vector<Enrollment*> rows = repo_->EnrollmentsOfTicket(tid);
    for (size_t j = 0; j < rows.size(); ++j) {
      Enrollment* e = rows[j];
      if (e->status == ENR_WAITLISTED) {
        // 候补未轮到：转终态，不占名额，也不产生退款（未
        // 曾支付）
        machine_.Apply(e, ENR_WAITLIST_CLOSED, kActorJob, 0, now);
        q.remove(e->enrollNo);
        ++closed;
      } else if (e->status == ENR_PENDING_PAYMENT) {
        // REQ-010：截止仍未确认付款，取消并释放名额
        Transaction txn(repo_, tid, "截止清理");
        txn.TrackEnrollment(e->enrollNo);
        txn.ChangeQuota(e->quantity);
        Result r = machine_.Apply(e, ENR_CANCELED, kActorJob, 0, now);
        if (r.ok && txn.Commit()) {
          e->cancelReason = "报名截止时仍未确认支付";
          ++closed;
        }
      }
    }
  }
  a->status = ACT_ENROLL_CLOSED;
  a->version += 1;
  repo_->PutActivity(*a);
  audit_->append(LogEntry(LOG_QUOTA_ADJUST, 0, str::Num(activityId), "截止处"
      "理",
                          "候补结束 " + str::Num(closed) + " 条"));
  return closed;
}

int WaitlistPromotionJob::sweepReplacementTimeout() {
  int swept = 0;
  int64_t now = ServerClock::Instance().Now();
  int64_t window = limits::kReplacementWindowMinutes * ServerClock::kMinute;
  std::vector<Activity*> acts = repo_->Activities();
  for (size_t i = 0; i < acts.size(); ++i) {
    std::vector<Enrollment*> rows =
        repo_->EnrollmentsOfActivity(acts[i]->activityId);
    for (size_t j = 0; j < rows.size(); ++j) {
      Enrollment* e = rows[j];
      if (e->status != ENR_REPLACEMENT_PENDING) continue;
      if (now - e->notifyTime <= window) continue;
      std::lock_guard<std::mutex> guard(repo_->LockFor(e->ticketTypeId));
      Transaction txn(repo_, e->ticketTypeId, "递补超时");
      txn.TrackEnrollment(e->enrollNo);
      txn.ChangeQuota(e->quantity);
      Result r = machine_.Apply(e, ENR_CANCELED, kActorSystem, 0, now);
      if (!r.ok) {
        txn.Rollback();
        continue;
      }
      e->overdueTimes += 1;
      e->cancelReason = "递补通知后超时限未确认";
      if (e->overdueTimes >= limits::kMaxOverdueTimes) {
        // REQ-021：连续两次逾期，本轮不再为其递补
        repo_->QueueOf(e->ticketTypeId).Block(e->participantId);
      }
      audit_->append(LogEntry(LOG_REPLACEMENT_CONFIRM, 0, e->enrollNo, "超时"
          "顺延",
                              "第 " + str::Num(e->overdueTimes) + " "
                                  "次逾期"));
      if (txn.Commit()) {
        ++swept;
        capacity_->tryPromote(e->ticketTypeId, 1);
      }
    }
  }
  return swept;
}

int WaitlistPromotionJob::markAbsent() {
  int marked = 0;
  int64_t now = ServerClock::Instance().Now();
  std::vector<Activity*> acts = repo_->Activities();
  for (size_t i = 0; i < acts.size(); ++i) {
    std::vector<ActivitySession> sessions =
        repo_->SessionsOf(acts[i]->activityId);
    for (size_t s = 0; s < sessions.size(); ++s) {
      if (now < sessions[s].endTime) continue;   // 签到窗口未关闭
      std::vector<Enrollment*> rows = repo_->EnrollmentsOfActivity(
          acts[i]->activityId);
      for (size_t j = 0; j < rows.size(); ++j) {
        Enrollment* e = rows[j];
        if (e->sessionId != sessions[s].sessionId) continue;
        if (e->status != ENR_CONFIRMED) continue;
        Result r = machine_.Apply(e, ENR_ABSENT, kActorJob, 0, now);
        if (r.ok) ++marked;   // REQ-030：已确认未签到记缺席，不自动占下一轮名额
      }
    }
  }
  if (marked > 0) {
    audit_->append(LogEntry(LOG_CHECKIN, 0, "定时任务", "标记缺席",
                            str::Num(marked) + " 条"));
  }
  return marked;
}

ConsistencyReport WaitlistPromotionJob::reconcileAll() {
  return capacity_->reconcile(0);
}

void WaitlistPromotionJob::tick() {
  std::vector<Activity*> acts = repo_->Activities();
  for (size_t i = 0; i < acts.size(); ++i) {
    onDeadlinePassed(acts[i]->activityId);
  }
  sweepReplacementTimeout();
  markAbsent();
}

// ---------------- AppContext ----------------

AppContext::AppContext()
    : repo_(Repository::Instance()),
      clock_(ServerClock::Instance()),
      audit_(&repo_),
      notify_(&repo_),
      capacity_(&repo_, &audit_, &notify_),
      enrollment_(&repo_, &capacity_, &audit_, &notify_),
      checkin_(&repo_, &audit_),
      activity_(&repo_, &audit_, &notify_),
      review_(&repo_, &audit_, &notify_),
      exporter_(&repo_, &audit_),
      job_(&repo_, &capacity_, &notify_, &audit_) {}

AppContext& AppContext::Instance() {
  static AppContext ctx;
  return ctx;
}

void AppContext::Rebuild() {
  audit_ = AuditLogService(&repo_);
  notify_ = NotificationService(&repo_);
  capacity_ = CapacityService(&repo_, &audit_, &notify_);
  enrollment_ = EnrollmentService(&repo_, &capacity_, &audit_, &notify_);
  checkin_ = CheckinService(&repo_, &audit_);
  activity_ = ActivityManageService(&repo_, &audit_, &notify_);
  review_ = ReviewService(&repo_, &audit_, &notify_);
  exporter_ = ExportService(&repo_, &audit_);
  job_ = WaitlistPromotionJob(&repo_, &capacity_, &notify_, &audit_);
}
