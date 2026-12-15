// 审核工作流（M8）与名单导出（M7）的实现。
// 导出必须一次读数、同一时点落盘，并给下载链接挂 30 分
// 钟时效（REQ-013/029）。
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

// 快照文件名只保留安全字符，避免编号里的符号影响路径
std::string SafeName(const std::string& raw) {
  std::string out;
  for (size_t i = 0; i < raw.size(); ++i) {
    char c = raw[i];
    bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_';
    out += ok ? c : '_';
  }
  return out;
}

bool StatusMatches(const std::string& filter, EnrollmentStatus s) {
  if (filter.empty() || filter == "全部") return true;
  std::vector<std::string> names = str::Split(filter, ',');
  std::string want = EnrollmentStatusName(s);
  for (size_t i = 0; i < names.size(); ++i) {
    if (str::Trim(names[i]) == want) return true;
  }
  return false;
}

}  // namespace

// ---------------- ReviewService ----------------

ReviewService::ReviewService(Repository* repo, AuditLogService* audit,
                             NotificationService* notify)
    : repo_(repo), audit_(audit), notify_(notify) {}

Result ReviewService::submitQualification(int64_t organizerId,
                                         const std::string& materials) {
  Account* a = repo_->FindAccount(organizerId);
  if (a == NULL || a->role != ROLE_ORGANIZER) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只有组织者能提交"
        "资质");
  }
  Organizer* o = static_cast<Organizer*>(a);
  if (o->qualification == QUAL_APPROVED) {
    return RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT, "资质已通过，"
        "无需重复提交");
  }
  if (str::Trim(materials).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "请提供申请材料说"
        "明");
  }
  QualificationReview q;
  q.id = repo_->NextId("qualification_review");
  q.organizerId = organizerId;
  q.materials = materials;
  q.submitTime = ServerClock::Instance().Now();
  q.handleTime = 0;
  repo_->PutQualification(q);
  o->qualification = QUAL_PENDING;
  audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, organizerId, str::Num(q.id), ""
      "提"
      "交",
                          materials));
  Result r = Result::Success("资质材料已提交，"
      "等待管理员审核", str::Num(q.id));
  r.nextStep = "审核通过前无法创建新活动（REQ-031）";
  return r;
}

Result ReviewService::reviewQualification(int64_t reviewId, bool pass,
                                          const std::string& reason,
                                          int64_t adminId) {
  Account* op = repo_->FindAccount(adminId);
  if (op == NULL || op->role != ROLE_ADMIN) {
    audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, adminId, str::Num(reviewId),
                            "拒绝（越权）", ""));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "资质审核只能由管"
        "理员执行");
  }
  std::vector<QualificationReview> all = repo_->Qualifications(true);
  QualificationReview* target = NULL;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].id == reviewId) target = &all[i];
  }
  if (target == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此申"
      "请");
  if (!pass && str::Trim(reason).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "驳回必须填写理由（"
        "REQ-014）");
  }
  target->result = pass ? REVIEW_APPROVED : REVIEW_REJECTED;
  target->reason = reason;
  target->handleTime = ServerClock::Instance().Now();
  repo_->PutQualification(*target);
  Account* o = repo_->FindAccount(target->organizerId);
  if (o != NULL && o->role == ROLE_ORGANIZER) {
    static_cast<Organizer*>(o)->qualification =
        pass ? QUAL_APPROVED : QUAL_REJECTED;
  }
  audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, adminId, str::Num(reviewId),
                          pass ? "通过" : "驳回", reason));
  notify_->notifyReviewResult(target->organizerId, "组织者资"
      "质", pass, reason);
  return Result::Success(pass ? "资质已通"
      "过" : "资质已驳回", str::Num(reviewId));
}

Result ReviewService::applyExtension(int64_t activityId, int64_t applicantId,
                                    int64_t newDeadline,
                                    const std::string& reason) {
  Activity* a = repo_->FindActivity(activityId);
  if (a == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活动");
  if (a->organizerId != applicantId) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只能为本人活动申"
        "请延长");
  }
  int64_t now = ServerClock::Instance().Now();
  if (newDeadline <= a->enrollEndTime) {
    return RejectCatalog::Of(REJECT_EXTENSION_INVALID,
                             "新截止时间必须晚于当前截止时间");
  }
  if (newDeadline <= now) {
    return RejectCatalog::Of(REJECT_EXTENSION_INVALID,
                             "新截止时间必须晚于当前服务器时间");
  }
  ExtensionRequest r;
  r.id = repo_->NextId("extension_request");
  r.activityId = activityId;
  r.applicantId = applicantId;
  r.newDeadline = newDeadline;
  r.reason = reason;
  r.applyTime = now;
  repo_->PutExtension(r);
  audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, applicantId, str::Num(r.id), ""
      "申"
      "请",
                          "延长至 " + ServerClock::Format(newDeadline)));
  Result ok = Result::Success("延长申请已提交", str::Num(r.id));
  ok.nextStep = "管理员审批通过后才生效（REQ-016）";
  return ok;
}

Result ReviewService::reviewExtension(int64_t requestId, bool pass,
                                     const std::string& reason,
                                     int64_t adminId) {
  Account* op = repo_->FindAccount(adminId);
  if (op == NULL || op->role != ROLE_ADMIN) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "延长审批只能由管"
        "理员执行");
  }
  std::vector<ExtensionRequest> all = repo_->Extensions(true);
  ExtensionRequest* target = NULL;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].id == requestId) target = &all[i];
  }
  if (target == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此申"
      "请");
  if (!pass && str::Trim(reason).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "驳回必须填写理由");
  }
  target->result = pass ? REVIEW_APPROVED : REVIEW_REJECTED;
  target->reason = reason;
  target->handleTime = ServerClock::Instance().Now();
  repo_->PutExtension(*target);
  Activity* a = repo_->FindActivity(target->activityId);
  if (a != NULL) {
    if (pass) {
      a->enrollEndTime = target->newDeadline;
      a->version += 1;   // REQ-023：截止时间变化后旧页面提交要被判为版本失配
      repo_->PutActivity(*a);
      notify_->notifyDeadlineExtended(*a, target->newDeadline);
    }
    Account* o = repo_->FindAccount(a->organizerId);
    if (o != NULL) notify_->notifyReviewResult(o->accountId, "报名期限延"
        "长", pass, reason);
  }
  audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, adminId, str::Num(requestId),
                          pass ? "批准" : "驳回", reason));
  return Result::Success(pass ? "已批准，"
      "截止时间已更新" : "已驳回",
                         str::Num(requestId));
}

Result ReviewService::submitKeyChange(int64_t activityId,
                                      const std::string& field,
                                      const std::string& oldValue,
                                      const std::string& newValue, bool
                                          critical,
                                      int64_t applicantId) {
  Activity* a = repo_->FindActivity(activityId);
  if (a == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活动");
  if (a->organizerId != applicantId && a->status != ACT_DRAFT) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只能变更本人活动"
        "信息");
  }
  if (str::Trim(field).empty() || str::Trim(newValue).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "变更项与新内容不能"
        "为空");
  }
  KeyInfoChange c;
  c.id = repo_->NextId("key_info_change");
  c.activityId = activityId;
  c.field = field;
  c.oldValue = oldValue;
  c.newValue = newValue;
  c.critical = critical;
  c.submitTime = ServerClock::Instance().Now();
  repo_->PutKeyChange(c);
  audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, applicantId, str::Num(c.id),
                          critical ? "申请（关键）" : "申请",
                          field + "：" + oldValue + " → " + newValue));
  Result r = Result::Success(critical ? "关键信息变更已提交审"
      "批" : "信息变更已记录",
                            str::Num(c.id));
  if (critical) r.nextStep = "管理员批准后才会通知已报名人员（"
      "REQ-026）";
  return r;
}

Result ReviewService::reviewKeyChange(int64_t changeId, bool pass,
                                      const std::string& reason,
                                      int64_t adminId) {
  Account* op = repo_->FindAccount(adminId);
  if (op == NULL || op->role != ROLE_ADMIN) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "信息变更审批只能"
        "由管理员执行");
  }
  std::vector<KeyInfoChange> all = repo_->KeyChanges(true);
  KeyInfoChange* target = NULL;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].id == changeId) target = &all[i];
  }
  if (target == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此变"
      "更");
  if (!pass && str::Trim(reason).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "驳回必须填写理由");
  }
  target->result = pass ? REVIEW_APPROVED : REVIEW_REJECTED;
  target->reason = reason;
  target->handleTime = ServerClock::Instance().Now();
  repo_->PutKeyChange(*target);
  Activity* a = repo_->FindActivity(target->activityId);
  if (a != NULL) {
    if (pass && target->field == "活动地点") a->intro = target->newValue;
    if (pass && target->field == "活动简介") a->intro = target->newValue;
    if (pass && target->field == "活动名称") a->title = target->newValue;
    if (pass) {
      a->version += 1;
      repo_->PutActivity(*a);
      if (target->critical) {
        notify_->notifyChange(*a, target->field + " 由 " + target->oldValue +
                                     " 变更为 " + target->newValue);
      }
    }
  }
  audit_->append(LogEntry(LOG_ACTIVITY_REVIEW, adminId, str::Num(changeId),
                          pass ? "批准" : "驳回", reason));
  return Result::Success(pass ? "变更已批"
      "准" : "变更已驳回", str::Num(changeId));
}

// ---------------- ExportService ----------------

ExportService::ExportService(Repository* repo, AuditLogService* audit)
    : repo_(repo), audit_(audit) {}

Result ExportService::exportRoster(const RosterFilter& filter,
                                   int64_t requesterId,
                                   ExportSnapshot* out) {
  Activity* a = repo_->FindActivity(filter.activityId);
  if (a == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活动");
  Account* op = repo_->FindAccount(requesterId);
  if (op == NULL || (op->role != ROLE_ORGANIZER && op->role != ROLE_ADMIN)) {
    audit_->append(LogEntry(LOG_ROSTER_EXPORT, requesterId,
        str::Num(a->activityId),
                            "拒绝（越权）", "导出名单"));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只有组织者本人或"
        "管理员能导出名单");
  }
  if (op->role == ROLE_ORGANIZER && a->organizerId != requesterId) {
    audit_->append(LogEntry(LOG_ROSTER_EXPORT, requesterId,
        str::Num(a->activityId),
                            "拒绝（越权）", "非本人活动"));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只能导出本人创建"
        "活动的名单");
  }
  // 快照的时点唯一，之后新产生的报名不会进入这份文件（REQ-013）
  int64_t snapshotTime = ServerClock::Instance().Now();
  std::vector<Enrollment*> all = repo_->EnrollmentsOfActivity(a->activityId);
  std::sort(all.begin(), all.end(),
            [](Enrollment* x, Enrollment* y) { return x->enrollNo <
                y->enrollNo; });

  std::vector<Enrollment*> rows;
  for (size_t i = 0; i < all.size(); ++i) {
    if (filter.sessionId != 0 && all[i]->sessionId != filter.sessionId)
        continue;
    if (filter.ticketTypeId != 0 && all[i]->ticketTypeId !=
        filter.ticketTypeId) {
      continue;
    }
    if (!StatusMatches(filter.statusNames, all[i]->status)) continue;
    rows.push_back(all[i]);
  }

  ExportSnapshot s;
  s.snapshotId = repo_->NextSnapshotId();
  s.activityId = a->activityId;
  s.requesterId = requesterId;
  s.dataTimePoint = snapshotTime;
  s.downloadExpireTime = snapshotTime +
                         limits::kDownloadWindowMinutes * ServerClock::kMinute;
  s.filterDesc = filter.Describe();
  s.rowCount = static_cast<int>(rows.size());

  std::ostringstream path;
  path << repo_->dataDir() << "/export_" << SafeName(s.snapshotId) << ".csv";
  s.filePath = path.str();

  std::ofstream f(s.filePath.c_str());
  if (!f.good()) {
    return RejectCatalog::Of(REJECT_PARAM_INVALID, "快照文件写入失败");
  }
  f << "报名编号;姓名;手机号;票种;状态;张数;已付金额;提交"
      "时间;签到时间\n";
  for (size_t i = 0; i < rows.size(); ++i) {
    TicketType* t = repo_->FindTicketType(rows[i]->ticketTypeId);
    f << rows[i]->enrollNo << ";" << rows[i]->participantName << ";"
      << str::MaskPhone(rows[i]->participantPhone) << ";"
      << (t == NULL ? "" : t->name) << ""
          ";" << EnrollmentStatusName(rows[i]->status)
      << ""
          ""
              ";" << rows[i]->quantity << ""
                  ";" << str::Yuan(rows[i]->paidAmount) << ";"
      << ServerClock::Format(rows[i]->submitTime) << ";"
      << (rows[i]->checkinTime == 0 ? ""
          "-" : ServerClock::Format(rows[i]->checkinTime))
      << "\n";
  }
  f.close();

  repo_->PutSnapshot(s);
  audit_->append(LogEntry(LOG_ROSTER_EXPORT, requesterId, s.snapshotId, "成"
      "功",
                          filter.Describe() + " "
                              "共 " + str::Num(s.rowCount) + " 行"));
  if (out != NULL) *out = s;
  Result r = Result::Success("名单快照已生成"
      " " + s.snapshotId, s.snapshotId);
  r.nextStep = "请在 " + str::Num(limits::kDownloadWindowMinutes) + " "
      "分钟内下载，"
      "超时后重新导出";
  r.amount = s.rowCount;
  return r;
}

Result ExportService::download(const std::string& snapshotId,
                               int64_t requesterId, std::string* path) {
  ExportSnapshot* s = repo_->FindSnapshot(snapshotId);
  if (s == NULL) return RejectCatalog::Of(REJECT_PARAM_INVALID, "无此快照");
  if (s->requesterId != requesterId) {
    audit_->append(LogEntry(LOG_ROSTER_EXPORT, requesterId, snapshotId, "拒绝"
        "（"
        "越权）",
                            "快照属于他人"));
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "只能下载本人发起"
        "的快照");
  }
  int64_t now = ServerClock::Instance().Now();
  if (now > s->downloadExpireTime) {
    audit_->append(LogEntry(LOG_ROSTER_EXPORT, requesterId, snapshotId, "拒绝"
        "（"
        "超时）",
                            "时效已过"));
    Result r = RejectCatalog::Of(REJECT_SNAPSHOT_EXPIRED);
    r.refId = snapshotId;
    return r;
  }
  std::ifstream in(s->filePath.c_str());
  if (!in.good()) {
    return RejectCatalog::Of(REJECT_PARAM_INVALID, "快照文件缺失，"
        "请重新导出");
  }
  if (path != NULL) *path = s->filePath;
  audit_->append(LogEntry(LOG_ROSTER_EXPORT, requesterId, snapshotId, "下载",
                          s->filePath));
  Result r = Result::Success("名单已导出到 " + s->filePath + "（" +
                                 str::Num(s->rowCount) + " 行，"
                                     "数据时点 " +
                                 ServerClock::Format(s->dataTimePoint) + "）",
                             snapshotId);
  int64_t left = (s->downloadExpireTime - now + 59) / 60;
  r.nextStep = "链接剩余有效时间约 " + str::Num(left) + " 分钟";
  return r;
}

int ExportService::BuildRefundList(int64_t activityId,
                                   const std::string& reason) {
  std::vector<Enrollment*> all = repo_->EnrollmentsOfActivity(activityId);
  int added = 0;
  for (size_t i = 0; i < all.size(); ++i) {
    Enrollment* e = all[i];
    if (e->paidAmount <= 0) continue;
    if (e->status != ENR_CANCELED && e->status != ENR_REFUNDED) continue;
    std::vector<RefundRecord> exist = repo_->Refunds(activityId, false);
    bool dup = false;
    for (size_t j = 0; j < exist.size(); ++j) {
      if (exist[j].enrollNo == e->enrollNo) dup = true;
    }
    if (dup) continue;
    RefundRecord rf;
    rf.id = repo_->NextId("refund_list");
    rf.enrollNo = e->enrollNo;
    rf.activityId = activityId;
    rf.amount = e->paidAmount;
    rf.createTime = ServerClock::Instance().Now();
    repo_->PutRefund(rf);
    ++added;
  }
  audit_->append(LogEntry(LOG_ENROLL_CANCEL, 0, str::Num(activityId), "生成"
      "应退名单",
                          reason + " 新增 " + str::Num(added) + " 条"));
  return added;
}

bool ExportService::StatsOf(int64_t activityId, std::vector<Stats>* out) {
  if (out == NULL) return false;
  out->clear();
  std::vector<TicketType> tickets = repo_->TicketTypesOfActivity(activityId);
  for (size_t i = 0; i < tickets.size(); ++i) {
    TicketCounters c = repo_->Counters(tickets[i].ticketTypeId);
    Stats s;
    s.activityId = activityId;
    s.total = c.total;
    s.remaining = c.remaining;
    s.confirmed = c.confirmed;
    s.pendingPay = c.pendingPay;
    s.replacementPending = c.replacementPending;
    s.waitlisted = c.waitlisted;
    s.checkedIn = c.checkedIn;
    s.absent = c.absent;
    s.canceled = c.canceled;
    s.refunded = c.refunded;
    s.residual = CapacityRule::Residual(c.total, c.remaining, c.confirmed,
                                       c.pendingPay, c.replacementPending);
    std::ostringstream eq;
    eq << tickets[i].name << "：" << c.total << " = " << c.remaining << " + "
       << c.confirmed << " + " << c.pendingPay << " + " << c.replacementPending
       << (s.residual == 0 ? "  ✓" : "  ✗ 残差 " + str::Num(s.residual));
    s.equation = eq.str();
    out->push_back(s);
  }
  return !out->empty();
}
