// 签到核验、活动管理、审核工作流、名单导出四个服务的
// 实现。
// 共同点：所有校验都在服务端做，界面只负责把 Result 里的
// 原因和下一步显示出来。
#include <cstdint>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "infra/store.h"
#include "services/app.h"

namespace {

const char* kActorChecker = "检票人员";
const char* kActorAdmin = "管理员";
const char* kActorOrganizer = "组织者";

bool IsEnrollNo(const std::string& s) {
  return s.size() >= 2 && (s[0] == 'E' || s[0] == 'e') && s[1] == '-';
}

bool IsEntryCode(const std::string& s) {
  return s.find('-') != std::string::npos && s.size() >= 8;
}

}  // namespace

// ---------------- CheckinService ----------------

CheckinService::CheckinService(Repository* repo, AuditLogService* audit)
    : repo_(repo), audit_(audit) {}

bool CheckinService::Authorized(int64_t checkerId, int64_t activityId) const {
  Account* a = const_cast<Repository*>(repo_)->FindAccount(checkerId);
  if (a == NULL) return false;
  if (a->role == ROLE_ADMIN) return true;
  if (a->role != ROLE_TICKET_CHECKER) return false;
  return static_cast<TicketChecker*>(a)->authorizedActivityId == activityId;
}

std::vector<Enrollment*> CheckinService::MatchByNameSuffix(
    const std::string& suffix) const {
  std::vector<Enrollment*> out;
  if (suffix.size() < 2) return out;
  std::vector<Enrollment*> all = repo_->AllEnrollments();
  for (size_t i = 0; i < all.size(); ++i) {
    const std::string& name = all[i]->participantName;
    if (name.size() >= suffix.size() &&
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
      out.push_back(all[i]);
    }
  }
  return out;
}

VerifyResult CheckinService::verify(const std::string& input,
                                    int64_t checkerId) {
  VerifyResult v;
  std::string key = str::Trim(input);
  if (key.empty()) {
    v.base = RejectCatalog::Of(REJECT_PARAM_INVALID, "请输入报名编号、"
        "姓名后四位或入场码");
    return v;
  }
  Account* checker = repo_->FindAccount(checkerId);
  if (checker == NULL || (checker->role != ROLE_TICKET_CHECKER &&
                          checker->role != ROLE_ADMIN)) {
    v.base = RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "当前账号没有检票"
        "权限");
    return v;
  }

  std::vector<Enrollment*> hits;
  if (IsEnrollNo(key)) {
    Enrollment* e = repo_->FindEnrollment(str::ToUpper(key));
    if (e != NULL) hits.push_back(e);
  } else if (IsEntryCode(key)) {
    std::vector<Enrollment*> all = repo_->AllEnrollments();
    for (size_t i = 0; i < all.size(); ++i) {
      if (str::MatchEntryCode(all[i]->enrollNo, key)) hits.push_back(all[i]);
    }
  } else {
    hits = MatchByNameSuffix(key);
  }

  if (hits.empty()) {
    v.base = RejectCatalog::Of(REJECT_PARAM_INVALID,
                               "没有匹配到报名记录：" + key);
    v.base.nextStep = "核对报名编号，或改用入场码查询";
    audit_->append(LogEntry(LOG_CHECKIN, checkerId, key, "拒绝（"
        "无此记录）", ""));
    return v;
  }
  if (hits.size() > 1) {
    // 姓名后四位命中多条：列出候选让检票人员点选，不自
    // 动取第一条
    v.base = RejectCatalog::Of(REJECT_PARAM_INVALID,
                               "按姓名匹配到 " + str::Num(hits.size()) +
                                   " 条记录");
    v.base.nextStep = "请让检票人员按报名编号或入场码二次确"
        "认";
    for (size_t i = 0; i < hits.size() && i < 8; ++i) {
      v.candidates.push_back(hits[i]->enrollNo + " /"
          " " + hits[i]->participantName +
                             " / " + str::MaskPhone(hits[i]->participantPhone));
    }
    return v;
  }

  Enrollment* e = hits[0];
  TicketType* t = repo_->FindTicketType(e->ticketTypeId);
  v.name = e->participantName;
  v.phoneMasked = str::MaskPhone(e->participantPhone);   // REQ-029
      // 检票端一律脱敏
  v.ticketName = t == NULL ? "" : t->name;
  v.statusText = EnrollmentStatusName(e->status);
  v.status = e->status;
  v.enrollNo = e->enrollNo;

  if (!Authorized(checkerId, e->activityId)) {
    v.base = RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                               "该票属于活动 " + str::Num(e->activityId) +
                                   "，不在您的授权范围内");
    v.base.nextStep = "请由该活动的授权检票人员核验，"
        "或请组织者调整授权";
    audit_->append(LogEntry(LOG_CHECKIN, checkerId, e->enrollNo,
                            "拒绝（越权）", "授权范围外"));
    return v;
  }
  if (e->status == ENR_CHECKED_IN) {
    v.alreadyCheckedIn = true;
    v.base = Result::Success("该记录已于"
        " " + ServerClock::Format(e->checkinTime) +
                                 " 由账号 " + str::Num(e->checkinOperatorId)
                                     +
                                 " 核验过，不重复计数",
                             e->enrollNo);
    v.base.nextStep = "如系误签，请在界面8 提交撤销签到申请";
    audit_->append(LogEntry(LOG_CHECKIN, checkerId, e->enrollNo, "重复核"
        "验", ""));
    return v;
  }
  Result applied = machine_.Apply(e, ENR_CHECKED_IN, kActorChecker, checkerId,
                                 ServerClock::Instance().Now());
  if (!applied.ok) {
    v.base = applied;
    v.base.nextStep += "（"
        "当前状态：" + std::string(EnrollmentStatusName(e->status)) + ""
            "）";
    audit_->append(LogEntry(LOG_CHECKIN, checkerId, e->enrollNo, "拒绝（"
        "状态）",
                            v.base.message));
    return v;
  }
  audit_->append(LogEntry(LOG_CHECKIN, checkerId, e->enrollNo, "核验通"
      "过", ""));
  v.base = Result::Success("核验通过，可入场", e->enrollNo);
  v.base.nextStep = "签到时间与经办人已记录";
  v.statusText = EnrollmentStatusName(e->status);
  return v;
}

void CheckinService::CheckinStats(int64_t activityId, int* total,
                                 int* checked) {
  *total = 0;
  *checked = 0;
  std::vector<Enrollment*> all = repo_->EnrollmentsOfActivity(activityId);
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i]->status == ENR_CONFIRMED || all[i]->status == ENR_CHECKED_IN ||
        all[i]->status == ENR_ABSENT) {
      ++(*total);
    }
    if (all[i]->status == ENR_CHECKED_IN) ++(*checked);
  }
}

Result CheckinService::applyRevoke(const std::string& enrollNo,
                                   const std::string& reason,
                                   int64_t applicantId) {
  Enrollment* e = repo_->FindEnrollment(enrollNo);
  if (e == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此报名"
      "记录");
  if (e->status != ENR_CHECKED_IN) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             "只有已签到的记录可以申请撤销");
  }
  if (!Authorized(applicantId, e->activityId)) {
    audit_->append(LogEntry(LOG_CHECKIN_REVOKE, applicantId, enrollNo,
                            "拒绝（越权）", ""));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                             "只能对本活动授权范围内的记录提交撤销申请");
  }
  if (str::Trim(reason).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "撤销申请须填写理"
        "由");
  }
  RevokeRequest r;
  r.id = repo_->NextId("revoke_request");
  r.enrollNo = enrollNo;
  r.activityId = e->activityId;
  r.applicantId = applicantId;
  r.reason = reason;
  r.applyTime = ServerClock::Instance().Now();
  r.executed = false;
  repo_->PutRevokeRequest(r);
  audit_->append(LogEntry(LOG_CHECKIN_REVOKE, applicantId, enrollNo, "申请提"
      "交",
                          reason));
  Result ok = Result::Success("撤销申请已提交，"
      "等待管理员审批", str::Num(r.id));
  ok.nextStep = "管理员在界面7 审批通过后状态才回退";
  return ok;
}

Result CheckinService::executeRevoke(int64_t requestId, int64_t adminId) {
  Account* a = repo_->FindAccount(adminId);
  if (a == NULL || a->role != ROLE_ADMIN) {
    audit_->append(LogEntry(LOG_CHECKIN_REVOKE, adminId, str::Num(requestId),
                            "拒绝（越权）", ""));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "撤销签到须由管理"
        "员执行");
  }
  RevokeRequest* r = repo_->FindRevokeRequest(requestId);
  if (r == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此申请");
  if (r->executed) return RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT,
                                            "该申请已执行过");
  Enrollment* e = repo_->FindEnrollment(r->enrollNo);
  if (e == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "记录已不"
      "存在");
  Result applied = machine_.Apply(e, ENR_CONFIRMED, kActorAdmin, adminId,
                                  ServerClock::Instance().Now());
  if (!applied.ok) return applied;
  r->adminId = adminId;
  r->result = REVIEW_APPROVED;
  r->executed = true;
  r->handleTime = ServerClock::Instance().Now();
  repo_->PutRevokeRequest(*r);
  audit_->append(LogEntry(LOG_CHECKIN_REVOKE, adminId, e->enrollNo, "撤销执"
      "行",
                          "申请人 " + str::Num(r->applicantId)));
  Result ok = Result::Success("已撤销签到，"
      "记录回到已确认", e->enrollNo);
  ok.nextStep = "名额不受影响（撤销签到不释放名额）";
  return ok;
}

// ---------------- ActivityManageService ----------------

ActivityManageService::ActivityManageService(Repository* repo,
                                             AuditLogService* audit,
                                             NotificationService* notify)
    : repo_(repo), audit_(audit), notify_(notify) {}

Result ActivityManageService::saveDraft(Activity* a) {
  Account* org = repo_->FindAccount(a->organizerId);
  if (org == NULL || org->role != ROLE_ORGANIZER) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只有组织者能创建"
        "活动");
  }
  if (!static_cast<Organizer*>(org)->canCreateActivity()) {
    return RejectCatalog::Of(
        REJECT_NOT_AUTHORIZED,
        "组织者资质为" + std::string(QualificationStatusName(
                                static_cast<Organizer*>(org)->qualification)));
  }
  if (str::Trim(a->title).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "活动名称不能为空");
  }
  if (a->enrollEndTime <= a->enrollStartTime) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID,
                             "报名截止时间必须晚于开始时间");
  }
  if (a->activityId == 0) {
    a->activityId = repo_->NextId("activity");
    a->status = ACT_DRAFT;
    a->version = 1;
    repo_->PutActivity(*a);
    audit_->append(LogEntry(LOG_ACTIVITY_CREATE, a->organizerId,
                            str::Num(a->activityId), "创建草稿", a->title));
    return Result::Success("草稿已保存", str::Num(a->activityId));
  }
  Activity* old = repo_->FindActivity(a->activityId);
  if (old == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活"
      "动");
  if (old->organizerId != a->organizerId && org->role != ROLE_ADMIN) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只能修改本人创建"
        "的活动");
  }
  if (old->status != ACT_DRAFT) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string(ActivityStatusName(old->status)) +
                                 "的活动不能直接改，请走关键信息变更");
  }
  a->version = old->version;
  a->status = old->status;
  repo_->PutActivity(*a);
  audit_->append(LogEntry(LOG_ACTIVITY_CREATE, a->organizerId,
                          str::Num(a->activityId), "修改草稿", a->title));
  return Result::Success("草稿已更新", str::Num(a->activityId));
}

Result ActivityManageService::submitForReview(int64_t activityId) {
  Activity* a = repo_->FindActivity(activityId);
  if (a == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活动");
  Result r = a->submitReview();
  if (!r.ok) return r;
  repo_->PutActivity(*a);
  audit_->append(LogEntry(LOG_ACTIVITY_CREATE, a->organizerId,
                          str::Num(activityId), "送审", a->title));
  return Result::Success("已送审，"
      "等待管理员处理", str::Num(activityId));
}

Result ActivityManageService::review(int64_t activityId, bool pass,
                                     const std::string& reason,
                                     int64_t adminId) {
  Account* a0 = repo_->FindAccount(adminId);
  if (a0 == NULL || a0->role != ROLE_ADMIN) {
    audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, adminId, str::Num(activityId),
                            "拒绝（越权）", ""));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "活动审核只能由管"
        "理员执行");
  }
  Activity* a = repo_->FindActivity(activityId);
  if (a == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活动");
  if (a->status != ACT_PENDING_REVIEW) {
    return RejectCatalog::Of(REJECT_STATE_FORBIDDEN,
                             std::string(ActivityStatusName(a->status)) +
                                 "不处于待审核状态");
  }
  if (!pass && str::Trim(reason).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "驳回必须填写理由");
  }
  a->status = pass ? ACT_ENROLLING : ACT_DRAFT;
  a->version += 1;
  repo_->PutActivity(*a);
  audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, adminId, str::Num(activityId),
                          pass ? "通过" : "驳回", reason));
  notify_->notifyReviewResult(a->organizerId, a->title, pass, reason);
  return Result::Success(pass ? "审核通过，"
      "活动已进入报名中" : "已驳回，退回草稿",
                         str::Num(activityId));
}

AdjustResult ActivityManageService::adjustQuota(int64_t ticketTypeId,
                                               int newTotal) {
  AdjustResult out;
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  if (t == NULL) {
    out.base = RejectCatalog::Of(REJECT_PARAM_INVALID, "无此票种");
    return out;
  }
  if (newTotal < limits::kMinQuota) {
    out.base = RejectCatalog::Of(REJECT_FIELD_INVALID, "名额至少为 1");
    return out;
  }
  TicketCounters c = repo_->Counters(ticketTypeId);
  out.lowerBound = c.effectiveOccupancy();
  if (!CapacityRule::checkLowerBound(newTotal, out.lowerBound)) {
    out.base = RejectCatalog::Of(REJECT_QUOTA_BELOW_USED,
                                 "目标名额 " + str::Num(newTotal) + " "
                                     "低于下限");
    out.base.nextStep = CapacityRule::DescribeBound(
        c.remaining, c.confirmed, c.pendingPay, c.replacementPending);
    audit_->append(LogEntry(LOG_QUOTA_ADJUST, t->activityId,
                            str::Num(ticketTypeId), "拒绝（低于下限）",
                            "目标 " + str::Num(newTotal)));
    return out;
  }
  int delta = newTotal - t->totalCount;
  t->totalCount = newTotal;
  t->remainingCount += delta;
  t->version += 1;
  repo_->PutTicketType(*t);
  audit_->append(LogEntry(LOG_QUOTA_ADJUST, t->activityId,
      str::Num(ticketTypeId),
                          "成功", (delta > 0 ? "+" : "") + str::Num(delta)));
  out.base = Result::Success("名额已调整为 " + str::Num(newTotal) +
                             "，剩余同步变为 " +
                                 str::Num(t->remainingCount),
                             str::Num(ticketTypeId));
  out.base.nextStep = "界面9 可查看守恒校验是否仍然通过";
  return out;
}

Result ActivityManageService::stopSale(int64_t ticketTypeId) {
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  if (t == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此票种");
  t->stopped = true;
  t->version += 1;
  repo_->PutTicketType(*t);
  audit_->append(LogEntry(LOG_QUOTA_ADJUST, t->activityId,
                          str::Num(ticketTypeId), "停售", t->name));
  Result r = Result::Success("该票种已停售", str::Num(ticketTypeId));
  r.nextStep = "已生成的报名记录不受影响；"
      "恢复开售再次操作本项";
  return r;
}

Result ActivityManageService::grantChecker(int64_t organizerId,
                                          int64_t checkerId,
                                          int64_t activityId, bool revoke) {
  Account* org = repo_->FindAccount(organizerId);
  Activity* a = repo_->FindActivity(activityId);
  Account* ck = repo_->FindAccount(checkerId);
  if (org == NULL || org->role != ROLE_ORGANIZER) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只有组织者能授权"
        "检票人员");
  }
  if (a == NULL || a->organizerId != organizerId) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只能授权本人活动"
        "的检票人员");
  }
  if (ck == NULL || ck->role != ROLE_TICKET_CHECKER) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "被授权账号不是检票"
        "人员");
  }
  TicketChecker* tc = static_cast<TicketChecker*>(ck);
  tc->authorizedActivityId = revoke ? 0 : activityId;
  audit_->append(LogEntry(LOG_ACTIVITY_CREATE, organizerId,
      str::Num(activityId),
                          revoke ? "撤销检票授权" : "授予检票授权",
                          str::MaskPhone(tc->phone)));
  return Result::Success(revoke ? "已撤销该账号在本活动的检票权"
      "限"
                                : "已授权该账号在本活动检票",
                        str::Num(checkerId));
}

Result ActivityManageService::cancelActivity(int64_t activityId,
                                            const std::string& reason,
                                            int64_t operatorId) {
  Activity* a = repo_->FindActivity(activityId);
  if (a == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活动");
  Account* op = repo_->FindAccount(operatorId);
  if (op == NULL || (op->role != ROLE_ORGANIZER && op->role != ROLE_ADMIN)) {
    audit_->append(LogEntry(LOG_ACTIVITY_CREATE, operatorId,
                            str::Num(activityId), "拒绝（"
                                "越权）", "活动取消"));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED,
                             "活动取消只能由组织者本人或管理员执行");
  }
  if (op->role == ROLE_ORGANIZER && a->organizerId != operatorId) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只能取消本人创建"
        "的活动");
  }
  if (a->status == ACT_CANCELED) {
    return RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT, "该活动已取消");
  }
  if (str::Trim(reason).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "取消活动须填写原"
        "因");
  }
  a->status = ACT_CANCELED;
  a->version += 1;
  repo_->PutActivity(*a);

  int released = 0;
  int refunded = 0;
  std::vector<Enrollment*> all = repo_->EnrollmentsOfActivity(activityId);
  for (size_t i = 0; i < all.size(); ++i) {
    Enrollment* e = all[i];
    if (e->status == ENR_CHECKED_IN) continue;   // REQ-012：已签到不改状态
    if (e->occupiesQuota()) {
      Transaction txn(repo_, e->ticketTypeId, "活动取消");
      txn.TrackEnrollment(e->enrollNo);
      txn.ChangeQuota(e->quantity);
      Result applied = machine_.Apply(e, ENR_CANCELED,
                                      op->role == ROLE_ADMIN ? kActorAdmin
                                                             : kActorOrganizer,
                                      operatorId,
                                      ServerClock::Instance().Now());
      if (!applied.ok) {
        txn.Rollback();
        continue;
      }
      e->cancelReason = "活动取消：" + reason;
      if (e->paidAmount > 0) {
        RefundRecord rf;
        rf.id = repo_->NextId("refund_list");
        rf.enrollNo = e->enrollNo;
        rf.activityId = activityId;
        rf.amount = e->paidAmount;
        rf.createTime = ServerClock::Instance().Now();
        repo_->PutRefund(rf);
        ++refunded;
      }
      if (txn.Commit()) ++released;
    } else if (e->status == ENR_WAITLISTED) {
      machine_.Apply(e, ENR_CANCELED, kActorAdmin, operatorId,
                     ServerClock::Instance().Now());
      WaitlistQueue& q = repo_->QueueOf(e->ticketTypeId);
      q.remove(e->enrollNo);
      ++released;
    }
  }
  notify_->notifyActivityCanceled(*a, reason);
  audit_->append(LogEntry(LOG_ACTIVITY_CREATE, operatorId, str::Num(activityId),
                          "活动取消",
                          reason + "；释放名额 " + str::Num(released) +
                              "，应退 " + str::Num(refunded) + " 条"));
  Result r = Result::Success("活动已取消", str::Num(activityId));
  r.nextStep = "已签到记录保持原状态并标注活动中止；"
      "应退名单可在界面9 查看";
  return r;
}
