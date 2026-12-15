// EnrollmentService：表单令牌、幂等、版本校验、记录生成、取
// 消与递补确认。
// 校验顺序照实验二活动图：格式 → 请求标识 → 版本与状
// 态，
// 先判幂等再判版本，重复提交才会稳定返回第一次的结果
// 而不是"请刷新"。
#include <cstdint>
#include <algorithm>
#include <string>
#include <vector>

#include "common/clock.h"
#include "common/crypto.h"
#include "infra/store.h"
#include "services/app.h"

namespace {

const char* kActorParticipant = "参与者";

bool StatusIs(const Enrollment* e, EnrollmentStatus s) {
  return e->status == s;
}

}  // namespace

EnrollmentService::EnrollmentService(Repository* repo, CapacityService*
    capacity,
                                     AuditLogService* audit,
                                     NotificationService* notify)
    : repo_(repo), capacity_(capacity), audit_(audit), notify_(notify) {}

FormToken EnrollmentService::openForm(int64_t sessionId, int64_t ticketTypeId,
                                      int64_t participantId) {
  FormToken f;
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  ActivitySession* s = repo_->FindSession(sessionId);
  if (t == NULL || s == NULL) return f;
  f.requestToken = repo_->NextToken();
  f.pageVersion = t->version;
  f.ticketTypeId = ticketTypeId;
  f.sessionId = sessionId;
  f.issuedAt = ServerClock::Instance().Now();
  f.valid = true;
  (void)participantId;
  return f;
}

Result EnrollmentService::validateFields(const EnrollCommand& cmd) const {
  if (str::Trim(cmd.name).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "姓名不能为空");
  }
  if (!str::IsValidPhone(cmd.phone)) {
    return RejectCatalog::Of(REJECT_PHONE_INVALID);
  }
  if (cmd.quantity <= 0) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "张数至少为 1");
  }
  if (cmd.requestToken.empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "缺少一次性请求标识"
        "，请回到确认页");
  }
  return Result::Success("字段校验通过");
}

Result EnrollmentService::checkDeadlineAndSale(const Activity* a,
                                              const TicketType* t) const {
  int64_t now = ServerClock::Instance().Now();
  if (a == NULL || t == NULL) {
    return RejectCatalog::Of(REJECT_PARAM_INVALID, "找不到该场次或票"
        "种");
  }
  if (a->status == ACT_CANCELED) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN, "活动已取消");
  }
  if (t->holdForManualCheck) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             "该票种对账未通过，已暂停新报名");
  }
  if (!a->canEnroll(now)) {
    return RejectCatalog::Of(REJECT_DEADLINE_PASSED);
  }
  if (t->stopped) {
    return RejectCatalog::Of(REJECT_SALE_STOPPED);
  }
  return Result::Success("状态允许");
}

EnrollResult EnrollmentService::submit(const EnrollCommand& cmd) {
  EnrollResult out;
  Activity* a = NULL;
  TicketType* t = repo_->FindTicketType(cmd.ticketTypeId);
  if (t != NULL) a = repo_->FindActivity(t->activityId);

  Result r = validateFields(cmd);
  if (!r.ok) {
    out.base = r;
    return out;
  }

  // REQ-020 幂等：唯一约束命中就返回第一次的结果，不新建
  // 记录
  Enrollment* dup = repo_->FindByToken(cmd.requestToken);
  if (dup != NULL) {
    out.base = RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT);
    out.base.refId = dup->enrollNo;
    out.enrollNo = dup->enrollNo;
    out.status = dup->status;
    out.amount = dup->paidAmount;
    audit_->append(LogEntry(LOG_ENROLL_SUBMIT, cmd.participantId, dup->enrollNo,
                            "拒绝（重复提交）", cmd.requestToken));
    return out;
  }

  r = checkDeadlineAndSale(a, t);
  if (!r.ok) {
    out.base = r;
    return out;
  }

  // REQ-023 版本号：过期页面一律拒绝
  if (cmd.pageVersion != t->version) {
    out.base = RejectCatalog::Of(REJECT_VERSION_STALE);
    audit_->append(LogEntry(LOG_ENROLL_SUBMIT, cmd.participantId,
                            t->name, "拒绝（版本失配）",
                            "提交 " + str::Num(cmd.pageVersion) + " 当前 " +
                                str::Num(t->version)));
    return out;
  }

  // REQ-007 限购：既看本次张数，也看本人已占张数
  if (cmd.quantity > t->perUserLimit) {
    out.base = RejectCatalog::Of(REJECT_PER_USER_LIMIT,
                                 "本票种每人限购 " +
                                     str::Num(t->perUserLimit) +
                                     " 张");
    return out;
  }
  int mine = 0;
  std::vector<Enrollment*> olds = repo_->EnrollmentsOfParticipant(
      cmd.participantId);
  for (size_t i = 0; i < olds.size(); ++i) {
    if (olds[i]->ticketTypeId == cmd.ticketTypeId && !olds[i]->isClosed()) {
      mine += olds[i]->quantity;
    }
  }
  if (mine + cmd.quantity > t->perUserLimit) {
    out.base = RejectCatalog::Of(REJECT_PER_USER_LIMIT,
                                 "您已占 " + str::Num(mine) + " 张，"
                                     "本票种每人限购 " +
                                     str::Num(t->perUserLimit) + " 张");
    return out;
  }

  std::lock_guard<std::mutex> guard(repo_->LockFor(cmd.ticketTypeId));
  Transaction txn(repo_, cmd.ticketTypeId, "报名提交");

  if (t->remainingCount >= cmd.quantity) {
    // 名额够：同一事务里扣名额 + 写记录 + 写日志（REQ-019）
    std::string no = repo_->NextEnrollNo();
    Enrollment e;
    e.enrollNo = no;
    e.activityId = a->activityId;
    e.sessionId = cmd.sessionId;
    e.ticketTypeId = cmd.ticketTypeId;
    e.participantId = cmd.participantId;
    e.participantName = str::Trim(cmd.name);
    e.participantPhone = cmd.phone;
    e.quantity = cmd.quantity;
    e.paidAmount = t->freeTicket ? 0 : t->price * cmd.quantity;
    e.requestToken = cmd.requestToken;
    e.pageVersion = cmd.pageVersion;
    e.submitTime = ServerClock::Instance().Now();
    e.entryCode = str::MakeEntryCode(no);
    e.status = t->freeTicket ? ENR_CONFIRMED : ENR_PENDING_PAYMENT;
    txn.TrackNewEnrollment(no);
    txn.ChangeQuota(-cmd.quantity);
    if (!repo_->InsertEnrollment(e)) {
      txn.Rollback();
      out.base = RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT);
      return out;
    }
    Result lg = audit_->append(LogEntry(LOG_ENROLL_SUBMIT, cmd.participantId,
                                        no, "成功",
                                        t->name + " "
                                            "×" + str::Num(cmd.quantity)));
    if (!lg.ok || !txn.Commit()) {
      // REQ-032：日志写失败，名额与记录一起回滚，标识保持
      // 可用
      out.base = RejectCatalog::Of(REJECT_PARAM_INVALID,
                                   "提交未完成，名额未扣减");
      out.base.nextStep = "请保持同一请求标识直接重试";
      return out;
    }
    out.base = Result::Success(t->freeTicket ? "报名成功，状态已确认"
                                             : "报名成功，"
                                                 "请在截止前完成线下支付",
                               no);
    out.enrollNo = no;
    out.status = e.status;
    out.amount = e.paidAmount;
    return out;
  }

  // 名额不够：事务回滚，按参与者选择走候补或拒绝（REQ-009、REQ-033）
  txn.Rollback();
  WaitlistQueue& q = repo_->QueueOf(cmd.ticketTypeId);
  if (!cmd.joinWaitlistIfFull || !a->replacementEnabled || q.closed() ||
      q.Blocked(cmd.participantId)) {
    out.base = RejectCatalog::Of(REJECT_QUOTA_FULL);
    return out;
  }
  std::string no = repo_->NextEnrollNo();
  Enrollment e;
  e.enrollNo = no;
  e.activityId = a->activityId;
  e.sessionId = cmd.sessionId;
  e.ticketTypeId = cmd.ticketTypeId;
  e.participantId = cmd.participantId;
  e.participantName = str::Trim(cmd.name);
  e.participantPhone = cmd.phone;
  e.quantity = cmd.quantity;
  e.paidAmount = 0;
  e.requestToken = cmd.requestToken;
  e.pageVersion = cmd.pageVersion;
  e.submitTime = ServerClock::Instance().Now();
  e.entryCode = str::MakeEntryCode(no);
  e.status = ENR_WAITLISTED;
  int pos = capacity_->enrollWaitlist(&e);
  if (!repo_->InsertEnrollment(e)) {
    out.base = RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT);
    return out;
  }
  audit_->append(LogEntry(LOG_ENROLL_SUBMIT, cmd.participantId, no,
                          "候补登记", "位次 " + str::Num(pos)));
  out.base = Result::Success("名额已满，已为您登记候补", no);
  out.base.nextStep = "排在第 " + str::Num(pos) + " 位，"
      "名额释放时会收到站内通知";
  out.enrollNo = no;
  out.status = ENR_WAITLISTED;
  out.position = pos;
  return out;
}

EnrollResult EnrollmentService::cancel(const std::string& enrollNo,
                                       int64_t operatorId,
                                       const std::string& reason) {
  EnrollResult out;
  Enrollment* e = repo_->FindEnrollment(enrollNo);
  if (e == NULL) {
    out.base = RejectCatalog::Of(REJECT_PARAM_INVALID, "找不到该报名记"
        "录");
    return out;
  }
  if (e->participantId != operatorId) {
    out.base = RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                                 "只能取消本人的报名记录");
    audit_->append(LogEntry(LOG_ENROLL_CANCEL, operatorId, enrollNo,
                            "拒绝（越权）", "记录属于他人"));
    return out;
  }
  Activity* a = repo_->FindActivity(e->activityId);
  int64_t deadline = a == NULL ? 0 : a->enrollEndTime;
  out.base = e->requestCancel(ServerClock::Instance().Now(), deadline);
  if (!out.base.ok) {
    out.status = e->status;
    return out;
  }

  bool occupied = e->occupiesQuota();
  Transaction txn(repo_, e->ticketTypeId, "取消报名");
  txn.TrackEnrollment(enrollNo);
  if (occupied) txn.ChangeQuota(e->quantity);

  Result applied = machine_.Apply(e, ENR_CANCELED, kActorParticipant,
                                  operatorId, ServerClock::Instance().Now());
  if (!applied.ok) {
    txn.Rollback();
    out.base = applied;
    return out;
  }
  e->cancelReason = reason.empty() ? "本人取消" : reason;
  if (e->paidAmount > 0) {
    RefundRecord rf;
    rf.id = repo_->NextId("refund_list");
    rf.enrollNo = enrollNo;
    rf.activityId = e->activityId;
    rf.amount = e->paidAmount;
    rf.marked = false;
    rf.createTime = ServerClock::Instance().Now();
    repo_->PutRefund(rf);   // REQ-008：应退名单
  }
  WaitlistQueue& q = repo_->QueueOf(e->ticketTypeId);
  q.remove(enrollNo);

  Result lg = audit_->append(LogEntry(LOG_ENROLL_CANCEL, operatorId, enrollNo,
                                      "成功", reason));
  if (!lg.ok || !txn.Commit()) {
    txn.Rollback();
    out.base = RejectCatalog::Of(REJECT_PARAM_INVALID, "取消未完成");
    out.base.nextStep = "名额未变动，请稍后重试";
    return out;
  }
  if (occupied) capacity_->tryPromote(e->ticketTypeId, 1);
  std::string cancelText = occupied
      ? "已取消，名额已释放并通知下一位候补"
      : "已取消，候补位次已更新";
  out.base = Result::Success(cancelText, enrollNo);
  out.enrollNo = enrollNo;
  out.status = ENR_CANCELED;
  return out;
}

EnrollResult EnrollmentService::joinWaitlist(int64_t ticketTypeId,
                                            int64_t participantId,
                                            const std::string& requestToken) {
  EnrollResult out;
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  if (t == NULL) {
    out.base = RejectCatalog::Of(REJECT_PARAM_INVALID, "找不到该票种");
    return out;
  }
  Activity* a = repo_->FindActivity(t->activityId);
  Result r = checkDeadlineAndSale(a, t);
  if (!r.ok) {
    out.base = r;
    return out;
  }
  WaitlistQueue& q = repo_->QueueOf(ticketTypeId);
  if (q.closed() || !a->replacementEnabled) {
    out.base = RejectCatalog::Of(REJECT_DEADLINE_PASSED,
                                 "该票种候补队列已停止");
    return out;
  }
  if (q.Blocked(participantId)) {
    out.base = RejectCatalog::Of(
        REJECT_STATE_FORBIDDEN,
        "您已连续两次未在规定时限内确认递补，本轮不再为您递补");
    out.base.nextStep = "可关注同活动其他场次或票种";
    return out;
  }
  if (repo_->FindByToken(requestToken) != NULL) {
    out.base = RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT);
    return out;
  }
  Enrollment* mine = NULL;
  std::vector<Enrollment*> olds =
      repo_->EnrollmentsOfParticipant(participantId);
  for (size_t i = 0; i < olds.size(); ++i) {
    if (olds[i]->ticketTypeId == ticketTypeId &&
        StatusIs(olds[i], ENR_WAITLISTED)) {
      mine = olds[i];
      break;
    }
  }
  if (mine != NULL) {
    out.base = Result::Success("您已在该票种的候补队列"
        "中", mine->enrollNo);
    out.base.nextStep = "当前位次"
        " " + str::Num(q.PositionOf(mine->enrollNo));
    out.enrollNo = mine->enrollNo;
    out.status = ENR_WAITLISTED;
    out.position = q.PositionOf(mine->enrollNo);
    return out;
  }
  std::string no = repo_->NextEnrollNo();
  Enrollment e;
  e.enrollNo = no;
  e.activityId = a->activityId;
  e.sessionId = t->sessionId;
  e.ticketTypeId = ticketTypeId;
  e.participantId = participantId;
  Account* p = repo_->FindAccount(participantId);
  e.participantName = p == NULL ? "" : p->displayName;
  e.participantPhone = p == NULL ? "" : p->phone;
  e.quantity = 1;
  e.paidAmount = 0;
  e.requestToken = requestToken;
  e.pageVersion = t->version;
  e.submitTime = ServerClock::Instance().Now();
  e.entryCode = str::MakeEntryCode(no);
  e.status = ENR_WAITLISTED;
  int pos = capacity_->enrollWaitlist(&e);
  if (!repo_->InsertEnrollment(e)) {
    out.base = RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT);
    return out;
  }
  audit_->append(LogEntry(LOG_ENROLL_SUBMIT, participantId, no, "候补登记",
                          "位次 " + str::Num(pos)));
  out.base = Result::Success("已加入候补队列", no);
  out.base.nextStep = "排在第 " + str::Num(pos) + " 位，"
      "名额释放时会收到站内通知";
  out.enrollNo = no;
  out.status = ENR_WAITLISTED;
  out.position = pos;
  return out;
}

EnrollResult EnrollmentService::confirmReplacement(const std::string& enrollNo,
                                                  int64_t participantId,
                                                  bool accept) {
  EnrollResult out;
  Enrollment* e = repo_->FindEnrollment(enrollNo);
  if (e == NULL || e->status != ENR_REPLACEMENT_PENDING) {
    out.base = RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                                 "该记录不处于递补待确认状态");
    return out;
  }
  if (e->participantId != participantId) {
    out.base = RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                                 "只能确认发给本人的递补");
    return out;
  }
  int64_t now = ServerClock::Instance().Now();
  int64_t window = limits::kReplacementWindowMinutes * ServerClock::kMinute;
  TicketType* t = repo_->FindTicketType(e->ticketTypeId);

  if (now - e->notifyTime > window) {
    // REQ-021：逾期未确认，名额顺延，连续两次逾期本轮不再
    // 递补
    Transaction txn(repo_, e->ticketTypeId, "递补逾期");
    txn.TrackEnrollment(enrollNo);
    txn.ChangeQuota(e->quantity);
    e->overdueTimes += 1;
    Result applied = machine_.Apply(e, ENR_CANCELED, kActorParticipant,
                                    participantId, now);
    if (!applied.ok) {
      txn.Rollback();
      out.base = applied;
      return out;
    }
    e->cancelReason = "递补超时未确认";
    if (e->overdueTimes >= limits::kMaxOverdueTimes) {
      repo_->QueueOf(e->ticketTypeId).Block(e->participantId);
    }
    audit_->append(LogEntry(LOG_REPLACEMENT_CONFIRM, participantId, enrollNo,
                            "逾期顺延", "第"
                                " " + str::Num(e->overdueTimes) + " "
                                    "次逾期"));
    txn.Commit();
    capacity_->tryPromote(e->ticketTypeId, 1);
    out.base = RejectCatalog::Of(REJECT_DEADLINE_PASSED,
                                 "已超过 30 分钟确认时限");
    out.base.nextStep = "名额已顺延给下一位候补者";
    out.status = ENR_CANCELED;
    return out;
  }

  if (!accept) {
    Transaction txn(repo_, e->ticketTypeId, "放弃递补");
    txn.TrackEnrollment(enrollNo);
    txn.ChangeQuota(e->quantity);
    Result applied = machine_.Apply(e, ENR_CANCELED, kActorParticipant,
                                    participantId, now);
    if (!applied.ok) {
      txn.Rollback();
      out.base = applied;
      return out;
    }
    e->cancelReason = "本人放弃递补";
    e->overdueTimes += 1;
    if (e->overdueTimes >= limits::kMaxOverdueTimes) {
      repo_->QueueOf(e->ticketTypeId).Block(e->participantId);
    }
    audit_->append(LogEntry(LOG_REPLACEMENT_CONFIRM, participantId, enrollNo,
                            "放弃递补", "名额顺延"));
    txn.Commit();
    capacity_->tryPromote(e->ticketTypeId, 1);
    out.base = Result::Success("已放弃本次递补", enrollNo);
    out.base.nextStep = "名额已顺延给下一位候补者";
    out.status = ENR_CANCELED;
    return out;
  }

  EnrollmentStatus target =
      (t != NULL && t->freeTicket) ? ENR_CONFIRMED : ENR_PENDING_PAYMENT;
  Result applied = machine_.Apply(e, target, kActorParticipant, participantId,
                                  now);
  if (!applied.ok) {
    out.base = applied;
    return out;
  }
  if (t != NULL && !t->freeTicket) {
    e->paidAmount = t->price * e->quantity;   // 单价按确认时点重算
  }
  e->notifyTime = 0;
  e->overdueTimes = 0;
  repo_->QueueOf(e->ticketTypeId).ResetBlock(e->participantId);
  audit_->append(LogEntry(LOG_REPLACEMENT_CONFIRM, participantId, enrollNo,
                          "成功", std::string("转为") +
                                      EnrollmentStatusName(target)));
  out.base = Result::Success(target == ENR_CONFIRMED ? "递补确认成功"
                                                     : "递补成功，"
                                                         "待线下支付",
                             enrollNo);
  out.enrollNo = enrollNo;
  out.status = target;
  out.amount = e->paidAmount;
  return out;
}

std::vector<Enrollment*> EnrollmentService::MyEnrollments(
    int64_t participantId) {
  return repo_->EnrollmentsOfParticipant(participantId);
}
