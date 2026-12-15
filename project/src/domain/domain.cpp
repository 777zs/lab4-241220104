// 领域层实现：实体行为、候补队列、名额规则与状态机。
// 状态机是唯一能改 Enrollment.status 的地方（实验二设计原则2）。
#include "domain/domain.h"

#include <cstdint>
#include <algorithm>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "common/crypto.h"

namespace {

const char* kActorParticipant = "参与者";
const char* kActorOrganizer = "组织者";
const char* kActorChecker = "检票人员";
const char* kActorAdmin = "管理员";
const char* kActorJob = "定时任务";
const char* kActorSystem = "系统";

bool ActorIn(const std::string& actor, const char* a, const char* b = NULL,
             const char* c = NULL) {
  if (actor == a) return true;
  if (b != NULL && actor == b) return true;
  if (c != NULL && actor == c) return true;
  return false;
}

}  // namespace

Account::Account() {
  accountId = 0;
  role = ROLE_PARTICIPANT;
  failedAttempts = 0;
  lockedUntil = 0;
  enabled = true;
}

Account::Account(int64_t id, const std::string& phone,
                 const std::string& name, Role r) {
  accountId = id;
  this->phone = phone;
  displayName = name;
  role = r;
  failedAttempts = 0;
  lockedUntil = 0;
  enabled = true;
}

bool Account::verifyPassword(const std::string& plain) const {
  if (passwordHash.empty()) return false;
  return crypto::SecureEqual(passwordHash,
                             crypto::HashPassword(plain, passwordSalt));
}

bool Account::OnLoginFailed() {
  ++failedAttempts;
  if (failedAttempts >= limits::kMaxLoginFailures) {
    lockedUntil = ServerClock::Instance().Now() +
                  limits::kLockMinutes * ServerClock::kMinute;
    return true;   // 本次失败触发锁定
  }
  return false;
}

void Account::OnLoginSucceeded() {
  failedAttempts = 0;
  lockedUntil = 0;
}

bool Account::IsLocked(int64_t nowSeconds) const {
  return lockedUntil > 0 && nowSeconds < lockedUntil;
}

int Account::LockRemainingMinutes(int64_t nowSeconds) const {
  if (!IsLocked(nowSeconds)) return 0;
  int64_t left = lockedUntil - nowSeconds;
  return static_cast<int>((left + 59) / 60);
}

void Account::Unlock() {
  lockedUntil = 0;
  failedAttempts = 0;
}

Participant::Participant() : Account() { role = ROLE_PARTICIPANT; }

Participant::Participant(int64_t id, const std::string& phone,
                         const std::string& name)
    : Account(id, phone, name, ROLE_PARTICIPANT) {}

Organizer::Organizer() : Account() {
  role = ROLE_ORGANIZER;
  qualification = QUAL_NOT_SUBMITTED;
}

Organizer::Organizer(int64_t id, const std::string& phone,
                     const std::string& name)
    : Account(id, phone, name, ROLE_ORGANIZER) {
  qualification = QUAL_PENDING;
}

TicketChecker::TicketChecker() : Account() {
  role = ROLE_TICKET_CHECKER;
  authorizedActivityId = 0;
}

TicketChecker::TicketChecker(int64_t id, const std::string& phone,
                             const std::string& name, int64_t activity)
    : Account(id, phone, name, ROLE_TICKET_CHECKER) {
  authorizedActivityId = activity;
}

Admin::Admin() : Account() { role = ROLE_ADMIN; }

Admin::Admin(int64_t id, const std::string& phone, const std::string& name)
    : Account(id, phone, name, ROLE_ADMIN) {}

TicketType::TicketType() {
  ticketTypeId = 0;
  sessionId = 0;
  activityId = 0;
  totalCount = 0;
  remainingCount = 0;
  price = 0;
  perUserLimit = 1;
  stopped = false;
  freeTicket = false;
  version = 1;
  holdForManualCheck = false;
  effectiveOccupancy_ = 0;
  waitlistCount_ = 0;
}

TicketType::TicketType(int64_t id, int64_t sess, const std::string& n,
                       int total, int64_t p, int limit, bool free) {
  ticketTypeId = id;
  sessionId = sess;
  activityId = 0;
  name = n;
  totalCount = total;
  remainingCount = total;
  price = p;
  perUserLimit = limit;
  stopped = false;
  freeTicket = free;
  version = 1;
  holdForManualCheck = false;
  effectiveOccupancy_ = 0;
  waitlistCount_ = 0;
}

ActivitySession::ActivitySession() {
  sessionId = 0;
  activityId = 0;
  seqNo = 1;
  beginTime = 0;
  endTime = 0;
}

ActivitySession::ActivitySession(int64_t id, int64_t act, int no,
                                 int64_t begin, int64_t end,
                                 const std::string& v) {
  sessionId = id;
  activityId = act;
  seqNo = no;
  beginTime = begin;
  endTime = end;
  venue = v;
}

Activity::Activity() {
  activityId = 0;
  organizerId = 0;
  status = ACT_DRAFT;
  enrollStartTime = 0;
  enrollEndTime = 0;
  version = 1;
  replacementEnabled = true;
}

Activity::Activity(int64_t id, int64_t org, const std::string& t,
                   const std::string& cat, const std::string& c,
                   const std::string& camp, int64_t start, int64_t end) {
  activityId = id;
  organizerId = org;
  title = t;
  category = cat;
  club = c;
  campus = camp;
  enrollStartTime = start;
  enrollEndTime = end;
  status = ACT_DRAFT;
  version = 1;
  replacementEnabled = true;
}

Result Activity::submitReview() {
  if (status != ACT_DRAFT) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string("当前状态为") +
                                 ActivityStatusName(status) + "，"
                                     "只有草稿可送审");
  }
  if (enrollEndTime <= enrollStartTime) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID,
                             "报名截止时间需晚于开始时间，请先补全排期");
  }
  status = ACT_PENDING_REVIEW;
  return Result::Success("已提交审核，等待管理员在界面7 处理");
}

bool Activity::enrollOpen(int64_t nowSeconds) const {
  // REQ-010：截止判定一律取服务器时间，不由界面判断
  return nowSeconds >= enrollStartTime && nowSeconds < enrollEndTime;
}

bool Activity::canEnroll(int64_t nowSeconds) const {
  return (status == ACT_PUBLISHED || status == ACT_ENROLLING) &&
         enrollOpen(nowSeconds);
}

Enrollment::Enrollment() {
  activityId = 0;
  sessionId = 0;
  ticketTypeId = 0;
  participantId = 0;
  status = ENR_CONFIRMED;
  quantity = 1;
  paidAmount = 0;
  pageVersion = 0;
  submitTime = 0;
  cancelTime = 0;
  checkinTime = 0;
  checkinOperatorId = 0;
  notifyTime = 0;
  overdueTimes = 0;
}

bool Enrollment::occupiesQuota() const {
  // REQ-027 守恒式的左半：已确认、待支付、递补待确认占用
  // 名额；
  // 候补中与候补已结束不占用。
  return status == ENR_CONFIRMED || status == ENR_PENDING_PAYMENT ||
         status == ENR_REPLACEMENT_PENDING || status == ENR_CHECKED_IN ||
         status == ENR_ABSENT;
}

bool Enrollment::isClosed() const {
  return status == ENR_CANCELED || status == ENR_REFUNDED ||
         status == ENR_ABSENT || status == ENR_WAITLIST_CLOSED;
}

bool Enrollment::active() const {
  return status == ENR_CONFIRMED || status == ENR_CHECKED_IN;
}

Result Enrollment::requestCancel(int64_t nowSeconds,
                                 int64_t enrollEndTime) const {
  // 已签到先单独判定，否则会被下面的通用拒绝分支吞掉
  if (status == ENR_CHECKED_IN) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             "已签到记录须走撤销签到审批（界面7）");
  }
  if (status != ENR_CONFIRMED && status != ENR_PENDING_PAYMENT &&
      status != ENR_WAITLISTED && status != ENR_REPLACEMENT_PENDING) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string(EnrollmentStatusName(status)) +
                                 "状态的记录不能取消");
  }
  if (status == ENR_CONFIRMED && nowSeconds >= enrollEndTime) {
    return RejectCatalog::Of(REJECT_DEADLINE_PASSED);
  }
  return Result::Success("可以取消");
}

WaitlistQueue::WaitlistQueue() { closed_ = false; }

int WaitlistQueue::enqueue(Enrollment* e) {
  order_.push_back(e->enrollNo);
  e->status = ENR_WAITLISTED;
  return static_cast<int>(order_.size());
}

std::string WaitlistQueue::head() const {
  return order_.empty() ? "" : order_.front();
}

void WaitlistQueue::remove(const std::string& enrollNo) {
  std::vector<std::string>::iterator it =
      std::find(order_.begin(), order_.end(), enrollNo);
  if (it != order_.end()) order_.erase(it);
}

bool WaitlistQueue::Blocked(int64_t participantId) const {
  return std::find(blockedParticipants_.begin(), blockedParticipants_.end(),
                   participantId) != blockedParticipants_.end();
}

void WaitlistQueue::Block(int64_t participantId) {
  if (!Blocked(participantId)) blockedParticipants_.push_back(participantId);
}

void WaitlistQueue::ResetBlock(int64_t participantId) {
  std::vector<int64_t>::iterator it =
      std::find(blockedParticipants_.begin(), blockedParticipants_.end(),
                participantId);
  if (it != blockedParticipants_.end()) blockedParticipants_.erase(it);
}

void WaitlistQueue::close() {
  closed_ = true;
}

int WaitlistQueue::PositionOf(const std::string& enrollNo) const {
  for (size_t i = 0; i < order_.size(); ++i) {
    if (order_[i] == enrollNo) return static_cast<int>(i) + 1;
  }
  return 0;
}

bool CapacityRule::invariantHolds(int totalCount, int remainingCount,
                                 int confirmed, int pendingPay,
                                 int replacementPending) {
  return Residual(totalCount, remainingCount, confirmed, pendingPay,
                  replacementPending) == 0;
}

int CapacityRule::Residual(int totalCount, int remainingCount, int confirmed,
                          int pendingPay, int replacementPending) {
  // 残差为 0 才说明没有"多扣"或"漏还"
  return totalCount - (remainingCount + confirmed + pendingPay +
                      replacementPending);
}

bool CapacityRule::checkLowerBound(int totalQuota, int effectiveOccupancy) {
  // REQ-022：名额只能调高，或调低到不低于当前有效占用
  return totalQuota >= effectiveOccupancy;
}

std::string CapacityRule::DescribeBound(int remaining, int confirmed,
                                       int pendingPay,
                                       int replacementPending) {
  std::ostringstream os;
  os << "有效占用 " << (confirmed + pendingPay + replacementPending)
     << " 人（已确认 " << confirmed << "、待支付 " << pendingPay
     << "、"
         "递补待确认 " << replacementPending << "），"
             "剩余 " << remaining;
  return os.str();
}

EnrollmentStateMachine::EnrollmentStateMachine() {
  // 允许转换照抄实验二表 6；不在表里的转换一律拒绝。
  allowed_[ENR_PENDING_PAYMENT].push_back(ENR_CONFIRMED);
  allowed_[ENR_PENDING_PAYMENT].push_back(ENR_CANCELED);
  allowed_[ENR_PENDING_PAYMENT].push_back(ENR_REFUNDED);

  allowed_[ENR_CONFIRMED].push_back(ENR_CHECKED_IN);
  allowed_[ENR_CONFIRMED].push_back(ENR_CANCELED);
  allowed_[ENR_CONFIRMED].push_back(ENR_ABSENT);
  allowed_[ENR_CONFIRMED].push_back(ENR_REFUNDED);

  // REQ-011：撤销签到是 已签到 -> 已确认，且必须管理员执行
  allowed_[ENR_CHECKED_IN].push_back(ENR_CONFIRMED);
  allowed_[ENR_CHECKED_IN].push_back(ENR_CANCELED);

  allowed_[ENR_WAITLISTED].push_back(ENR_REPLACEMENT_PENDING);
  allowed_[ENR_WAITLISTED].push_back(ENR_CANCELED);
  allowed_[ENR_WAITLISTED].push_back(ENR_WAITLIST_CLOSED);

  allowed_[ENR_REPLACEMENT_PENDING].push_back(ENR_CONFIRMED);
  allowed_[ENR_REPLACEMENT_PENDING].push_back(ENR_PENDING_PAYMENT);
  allowed_[ENR_REPLACEMENT_PENDING].push_back(ENR_CANCELED);

  // 活动取消时已确认/待支付/递补待确认转已取消（REQ-012）
  // ，已签到除外
  allowed_[ENR_ABSENT].push_back(ENR_REFUNDED);
}

std::vector<EnrollmentStatus> EnrollmentStateMachine::AllowedTargets(
    EnrollmentStatus from) const {
  std::map<int, std::vector<EnrollmentStatus> >::const_iterator it =
      allowed_.find(from);
  if (it == allowed_.end()) return std::vector<EnrollmentStatus>();
  return it->second;
}

bool EnrollmentStateMachine::IsForbidden(EnrollmentStatus from,
                                        EnrollmentStatus to) const {
  // 状态图里显式标注的禁止转换（REQ-024）
  if (from == ENR_CHECKED_IN && to == ENR_PENDING_PAYMENT) return true;
  if (from == ENR_ABSENT && to == ENR_CHECKED_IN) return true;
  if (from == ENR_CANCELED && to == ENR_CONFIRMED) return true;
  if (from == ENR_CANCELED && to == ENR_CHECKED_IN) return true;
  if (from == ENR_REFUNDED && to == ENR_CONFIRMED) return true;
  if (from == ENR_WAITLISTED && to == ENR_CHECKED_IN) return true;
  if (from == ENR_CONFIRMED && to == ENR_WAITLISTED) return true;
  if (from == ENR_WAITLIST_CLOSED) return true;   // 终止态不再转出
  return false;
}

Result EnrollmentStateMachine::Check(EnrollmentStatus from,
                                    EnrollmentStatus to,
                                    const std::string& actor) const {
  if (from == to && from != ENR_CHECKED_IN) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string("起止状态同为") +
                                 EnrollmentStatusName(from));
  }
  if (IsForbidden(from, to)) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string(EnrollmentStatusName(from)) + " → " +
                                 EnrollmentStatusName(to) + " 是禁止转换");
  }
  std::map<int, std::vector<EnrollmentStatus> >::const_iterator it =
      allowed_.find(from);
  if (it == allowed_.end()) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string(EnrollmentStatusName(from)) +
                                 " 没有可用的后续状态");
  }
  if (std::find(it->second.begin(), it->second.end(), to) == it->second.end()) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string(EnrollmentStatusName(from)) + " → " +
                                 EnrollmentStatusName(to) + " "
                                     "不在允许清单内");
  }
  // 触发者校验：把表 6 的"触发者"列变成代码里的硬约束
  if (from == ENR_PENDING_PAYMENT && to == ENR_CONFIRMED) {
    if (!ActorIn(actor, kActorOrganizer, kActorAdmin)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "标记收款只能由组织者或管理员执行");
    }
  }
  if (from == ENR_CONFIRMED && to == ENR_CHECKED_IN) {
    if (!ActorIn(actor, kActorChecker, kActorAdmin)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "签到核验只能由检票人员或管理员执行");
    }
  }
  if (from == ENR_CHECKED_IN && to == ENR_CONFIRMED) {
    if (!ActorIn(actor, kActorAdmin)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "撤销签到须由管理员执行（REQ-011）");
    }
  }
  if (from == ENR_CONFIRMED && to == ENR_ABSENT) {
    if (!ActorIn(actor, kActorJob, kActorAdmin)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "缺席标记由定时任务或管理员触发");
    }
  }
  if (from == ENR_REPLACEMENT_PENDING &&
      (to == ENR_CONFIRMED || to == ENR_PENDING_PAYMENT)) {
    if (!ActorIn(actor, kActorParticipant)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "递补结果的确认须由候补者本人操作");
    }
  }
  if (from == ENR_REPLACEMENT_PENDING && to == ENR_CANCELED) {
    // 本人放弃，或定时任务判定超时后回收，两者都允许
    if (!ActorIn(actor, kActorParticipant, kActorJob, kActorSystem)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "递补记录只能由本人放弃或系统超时回收");
    }
  }
  if (from == ENR_WAITLISTED && to == ENR_REPLACEMENT_PENDING) {
    if (!ActorIn(actor, kActorJob, kActorSystem)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "递补只能由后台任务触发");
    }
  }
  if (to == ENR_WAITLIST_CLOSED) {
    if (!ActorIn(actor, kActorJob, kActorSystem)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "候补队列关闭由截止定时任务触发");
    }
  }
  if (to == ENR_REFUNDED) {
    if (!ActorIn(actor, kActorOrganizer, kActorAdmin)) {
      return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "退款标记只能由组织者或管理员执行");
    }
  }
  return Result::Success("允许转换");
}

Result EnrollmentStateMachine::Apply(Enrollment* e, EnrollmentStatus to,
                                    const std::string& actor,
                                    int64_t operatorId,
                                    int64_t nowSeconds) const {
  Result r = Check(e->status, to, actor);
  if (!r.ok) return r;
  EnrollmentStatus from = e->status;
  e->status = to;
  if (to == ENR_CHECKED_IN) {
    e->checkinTime = nowSeconds;
    e->checkinOperatorId = operatorId;
  } else if (to == ENR_CONFIRMED && from == ENR_CHECKED_IN) {
    e->checkinTime = 0;
    e->checkinOperatorId = 0;
  } else if (to == ENR_CANCELED) {
    e->cancelTime = nowSeconds;
  } else if (to == ENR_REPLACEMENT_PENDING) {
    e->notifyTime = nowSeconds;
  } else if (to == ENR_CONFIRMED && from == ENR_REPLACEMENT_PENDING) {
    e->notifyTime = 0;
  } else if (to == ENR_PENDING_PAYMENT && from == ENR_REPLACEMENT_PENDING) {
    e->notifyTime = 0;
  }
  r.refId = e->enrollNo;
  r.message = std::string(EnrollmentStatusName(from)) + " → " +
              EnrollmentStatusName(to);
  r.amount = 0;
  return r;
}

RevokeRequest::RevokeRequest() {
  id = 0;
  activityId = 0;
  applicantId = 0;
  adminId = 0;
  result = REVIEW_REJECTED;
  executed = false;
  applyTime = 0;
  handleTime = 0;
}

ExtensionRequest::ExtensionRequest() {
  id = 0;
  activityId = 0;
  applicantId = 0;
  newDeadline = 0;
  result = REVIEW_REJECTED;
  applyTime = 0;
  handleTime = 0;
}

KeyInfoChange::KeyInfoChange() {
  id = 0;
  activityId = 0;
  critical = true;
  result = REVIEW_REJECTED;
  submitTime = 0;
  handleTime = 0;
}

QualificationReview::QualificationReview() {
  id = 0;
  organizerId = 0;
  result = REVIEW_REJECTED;
  submitTime = 0;
  handleTime = 0;
}

RefundRecord::RefundRecord() {
  id = 0;
  activityId = 0;
  amount = 0;
  marked = false;
  createTime = 0;
  markTime = 0;
}

ExportSnapshot::ExportSnapshot() {
  activityId = 0;
  requesterId = 0;
  dataTimePoint = 0;
  downloadExpireTime = 0;
  rowCount = 0;
}

Notice::Notice() {
  noticeId = 0;
  userId = 0;
  type = NOTICE_REPLACEMENT;
  createTime = 0;
  read = false;
}

LogEntry::LogEntry() {
  logId = 0;
  type = LOG_LOGIN;
  operatorId = 0;
  happenTime = 0;
}

LogEntry::LogEntry(LogType t, int64_t op, const std::string& obj,
                   const std::string& res, const std::string& d) {
  logId = 0;
  type = t;
  operatorId = op;
  objectId = obj;
  result = res;
  detail = d;
  happenTime = ServerClock::Instance().Now();
}
