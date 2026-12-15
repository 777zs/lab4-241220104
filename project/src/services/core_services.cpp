// 报名处理与名额候补两个核心服务的实现（组件图里耦合
// 最紧的一对）。
// 名额扣减与记录写入必须落在同一个 Transaction 里，日志也
// 在同一事务内写，
// 这是 REQ-019、REQ-015、REQ-032 三条需求在代码上的落点。
#include <cstdint>
#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "infra/store.h"
#include "services/app.h"

namespace {

const char* kActorJob = "定时任务";

}  // namespace

// ---------------- AuditLogService ----------------

Result AuditLogService::append(const LogEntry& entry) {
  int64_t id = repo_->AppendLog(entry);
  lastWriteFailed_ = (id < 0);
  if (id < 0) {
    return RejectCatalog::Of(REJECT_PARAM_INVALID, "日志写入失败");
  }
  return Result::Success("日志已追加");
}

std::vector<LogEntry> AuditLogService::query(const std::string& type,
                                            const std::string& operatorName,
                                            int64_t activityId,
                                            int64_t from, int64_t to) {
  return repo_->QueryLogs(type, operatorName, activityId, from, to);
}

// ---------------- NotificationService ----------------

int64_t NotificationService::Add(int64_t userId, NoticeType type,
                                   const std::string& title,
                                   const std::string& body) {
  Notice n;
  n.noticeId = repo_->NextId("notice");
  n.userId = userId;
  n.type = type;
  n.title = title;
  n.body = body;
  n.createTime = ServerClock::Instance().Now();
  n.read = false;
  repo_->PutNotice(n);
  return n.noticeId;
}

void NotificationService::notifyPromotion(const Enrollment& e) {
  // 通知里给出时限与截止时刻，界面5 的倒计时以 notifyTime
  // 为起点（REQ-021）
  int64_t deadline = e.notifyTime +
                       limits::kReplacementWindowMinutes * ServerClock::kMinute;
  Add(e.participantId, NOTICE_REPLACEMENT, "名额递补通知",
      "报名记录 " + e.enrollNo + " 已轮到您，名额已锁定，"
          "请在 " +
          ServerClock::Format(deadline) + " 前确认（"
              "以服务器时间为准）");
}

void NotificationService::notifyChange(const Activity& a,
                                       const std::string& summary) {
  std::vector<Enrollment*> all = repo_->EnrollmentsOfActivity(a.activityId);
  std::vector<int64_t> notified;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i]->isClosed()) continue;
    if (std::find(notified.begin(), notified.end(), all[i]->participantId) !=
        notified.end()) {
      continue;
    }
    notified.push_back(all[i]->participantId);
    Add(all[i]->participantId, NOTICE_KEY_CHANGE, "活动关键信息变更",
        a.title + "：" + summary + "（变更已生效，"
            "以服务器时间为准）");
  }
}

void NotificationService::notifyActivityCanceled(const Activity& a,
                                                const std::string& reason) {
  std::vector<Enrollment*> all = repo_->EnrollmentsOfActivity(a.activityId);
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i]->status == ENR_CHECKED_IN) continue;
    Add(all[i]->participantId, NOTICE_ACTIVITY_CANCELED, "活动取消通知",
        a.title + " 已取消：" + reason + "；"
            "已支付金额进入应退名单，"
        "由组织者线下退款");
  }
}

void NotificationService::notifyReviewResult(int64_t userId,
                                             const std::string& what, bool pass,
                                             const std::string& reason) {
  Add(userId, NOTICE_REVIEW_RESULT, what + "审核结果",
      std::string(pass ? "已通过" : "已驳回") +
          (reason.empty() ? "" : "，理由：" + reason));
}

void NotificationService::notifyDeadlineExtended(const Activity& a,
                                                 int64_t newDeadline) {
  std::vector<Enrollment*> all = repo_->EnrollmentsOfActivity(a.activityId);
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i]->status != ENR_WAITLISTED) continue;
    Add(all[i]->participantId, NOTICE_DEADLINE_EXT, "报名截止时间延长",
        a.title + " 报名截止延长至 " + ServerClock::Format(newDeadline));
  }
}

void NotificationService::sendExternal(const std::string& channel,
                                       const std::string& target,
                                       const std::string& body) {
  // REQ-035 的外部渠道尚未确认，这里只留接口位并记一笔，
  // 不真实发送
  std::string line = channel + "|" + str::MaskPhone(target) + "|" + body;
  externalQueue_.push_back(line);
}

// ---------------- CapacityService ----------------

bool CapacityService::deductInTransaction(int64_t ticketTypeId, int qty) {
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  if (t == NULL || qty <= 0) return false;
  if (t->remainingCount < qty) return false;   // 不会扣成负数
  t->remainingCount -= qty;
  return true;
}

int CapacityService::enrollWaitlist(Enrollment* e) {
  WaitlistQueue& q = repo_->QueueOf(e->ticketTypeId);
  return q.enqueue(e);
}

int CapacityService::tryPromote(int64_t ticketTypeId, int maxCount) {
  WaitlistQueue& q = repo_->QueueOf(ticketTypeId);
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  if (t == NULL || q.closed()) return 0;
  int promoted = 0;
  while (promoted < maxCount && t->remainingCount > 0 && q.size() > 0) {
    std::string headNo = q.head();
    Enrollment* e = repo_->FindEnrollment(headNo);
    if (e == NULL) {
      q.remove(headNo);
      continue;
    }
    if (q.Blocked(e->participantId)) {
      // 同一人连续两次逾期，本轮不再递补（REQ-021）
      q.remove(headNo);
      continue;
    }
    EnrollmentStateMachine machine;
    Result r = machine.Apply(e, ENR_REPLACEMENT_PENDING, kActorJob, 0,
                             ServerClock::Instance().Now());
    if (!r.ok) {
      q.remove(headNo);
      continue;
    }
    if (!deductInTransaction(ticketTypeId, e->quantity)) {
      // 名额被别人抢先，回滚状态等下一轮
      e->status = ENR_WAITLISTED;
      e->notifyTime = 0;
      break;
    }
    q.remove(headNo);
    notify_->notifyPromotion(*e);
    audit_->append(LogEntry(LOG_REPLACEMENT_CONFIRM, 0, e->enrollNo, "自动递"
        "补",
                            "名额释放后锁定给队列首位"));
    ++promoted;
  }
  return promoted;
}

void CapacityService::releaseAndPromote(int64_t ticketTypeId) {
  std::lock_guard<std::mutex> guard(repo_->LockFor(ticketTypeId));
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  if (t == NULL) return;
  if (t->remainingCount < t->totalCount) ++t->remainingCount;
  tryPromote(ticketTypeId, 1);
}

ConsistencyReport CapacityService::reconcile(int64_t activityId) {
  ConsistencyReport rep;
  std::vector<TicketType> tickets;
  if (activityId == 0) {
    std::vector<Activity*> acts = repo_->Activities();
    for (size_t i = 0; i < acts.size(); ++i) {
      std::vector<TicketType> tt =
          repo_->TicketTypesOfActivity(acts[i]->activityId);
      tickets.insert(tickets.end(), tt.begin(), tt.end());
    }
  } else {
    tickets = repo_->TicketTypesOfActivity(activityId);
  }
  for (size_t i = 0; i < tickets.size(); ++i) {
    TicketCounters c;
    int residual = 0;
    ++rep.checked;
    if (!repo_->Reconcile(tickets[i].ticketTypeId, &c, &residual)) {
      ++rep.failed;
      TicketType* t = repo_->FindTicketType(tickets[i].ticketTypeId);
      if (t != NULL) t->holdForManualCheck = true;   // REQ-032
          // 的暂停新报名
      std::ostringstream os;
      os << "票种 " << tickets[i].name << " 守恒残差 " << residual
         << "（总数 " << c.total << "，剩余 " << c.remaining << "，"
             "已确认 "
         << c.confirmed << "，待支付 " << c.pendingPay << "，"
             "递补待确认 "
         << c.replacementPending << "）";
      rep.details.push_back(os.str());
    } else {
      ++rep.passed;
    }
  }
  return rep;
}

std::string ConsistencyReport::Summary() const {
  std::ostringstream os;
  os << "对账票种 " << checked << " 个，"
      "通过 " << passed << " 个，异常 "
     << failed << " 个";
  return os.str();
}

std::string RosterFilter::Describe() const {
  std::ostringstream os;
  os << "活动 " << activityId;
  if (sessionId != 0) os << "/场次 " << sessionId;
  if (ticketTypeId != 0) os << "/票种 " << ticketTypeId;
  os << "/状态 " << (statusNames.empty() ? "全部" : statusNames);
  return os.str();
}
