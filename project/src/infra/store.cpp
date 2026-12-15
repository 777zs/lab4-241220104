// 仓储与事务的实现。
#include "infra/store.h"

#include <cstdint>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "common/crypto.h"


void TicketCounters::clear() {
  total = remaining = confirmed = pendingPay = replacementPending = 0;
  waitlisted = waitlistClosed = checkedIn = absent = canceled = refunded = 0;
}

// ---------------- Transaction ----------------

Transaction::Transaction(Repository* repo, int64_t ticketTypeId,
                         const std::string& label) {
  repo_ = repo;
  ticketTypeId_ = ticketTypeId;
  label_ = label;
  quotaDelta_ = 0;
  logFails_ = false;
  finished_ = false;
  committed_ = false;
  rolledBack_ = false;
  TicketType* t = repo_->FindTicketType(ticketTypeId);
  savedRemaining_ = t ? t->remainingCount : 0;
}

Transaction::~Transaction() {
  if (!finished_) Rollback();
}

void Transaction::TrackEnrollment(const std::string& enrollNo) {
  if (savedEnrollments_.count(enrollNo)) return;
  Enrollment* e = repo_->FindEnrollment(enrollNo);
  if (e != NULL) savedEnrollments_[enrollNo] = *e;
}

void Transaction::TrackNewEnrollment(const std::string& enrollNo) {
  newEnrollments_.push_back(enrollNo);
}

void Transaction::ChangeQuota(int delta) {
  quotaDelta_ += delta;
  TicketType* t = repo_->FindTicketType(ticketTypeId_);
  if (t != NULL) t->remainingCount += delta;
}

bool Transaction::Commit() {
  if (finished_) return false;
  if (logFails_ || repo_->LogWriteBroken()) {
    // REQ-015、REQ-032：日志写不进去，业务必须一起回滚，
    // 请求标识保持可用，让调用方可以直接重试。
    Rollback();
    return false;
  }
  finished_ = true;
  committed_ = true;
  return true;
}

void Transaction::Rollback() {
  if (finished_) return;
  finished_ = true;
  rolledBack_ = true;
  TicketType* t = repo_->FindTicketType(ticketTypeId_);
  if (t != NULL) t->remainingCount = savedRemaining_;
  for (std::map<std::string, Enrollment>::const_iterator it =
           savedEnrollments_.begin();
       it != savedEnrollments_.end(); ++it) {
    repo_->PutEnrollment(it->second);
  }
  // 事务里新建的记录整条撤掉，请求标识随之释放，用户可
  // 直接重试（REQ-032）
  for (size_t i = 0; i < newEnrollments_.size(); ++i) {
    repo_->EraseEnrollment(newEnrollments_[i]);
  }
}

void Repository::EraseEnrollment(const std::string& enrollNo) {
  std::map<std::string, Enrollment>::iterator it = enrollments_.find(enrollNo);
  if (it == enrollments_.end()) return;
  tokenIndex_.erase(it->second.requestToken);
  enrollments_.erase(it);
}

// ---------------- Repository ----------------

Repository::Repository() {
  logWriteBroken_ = false;
  dataDir_ = "data";
}

Repository::~Repository() {
  // 账号与锁由 unique_ptr 持有，这里只清容器
  accounts_.clear();
  locks_.clear();
}

Repository& Repository::Instance() {
  static Repository repo;
  return repo;
}

std::string Repository::CsvPath(const std::string& table) const {
  return dataDir_ + "/" + table + ".csv";
}

int64_t Repository::NextId(const std::string& table) {
  std::map<std::string, int64_t>::iterator it = sequences_.find(table);
  if (it == sequences_.end()) {
    sequences_[table] = 1000;
    return 1000;
  }
  return ++it->second;
}

std::string Repository::NextEnrollNo() {
  // 序列从 1000 起，首个编号即实验二时序图里的 E-1001
  int64_t n = NextId("enrollment");
  char buf[24];
  // 编号形如 E-1001，与实验二时序图里的写法一致
  snprintf(buf, sizeof(buf), "E-%04lld", static_cast<int64_t>(n));
  return buf;
}

std::string Repository::NextToken() {
  std::string salt = crypto::MakeSalt();
  return "tk-" + str::ToUpper(salt.substr(0, 10));
}

std::string Repository::NextSnapshotId() {
  char buf[32];
  snprintf(buf, sizeof(buf), "SNAP-%lld-%lld",
           static_cast<int64_t>(ServerClock::Instance().Now()),
           static_cast<int64_t>(NextId("export_snapshot")));
  return buf;
}

bool Repository::AddAccount(Account* account) {
  if (account == NULL) return false;
  if (phoneIndex_.count(account->phone)) {
    return false;   // UK(phone)
  }
  accounts_[account->accountId].reset(account);
  phoneIndex_[account->phone] = account->accountId;
  return true;
}

Account* Repository::FindAccount(int64_t id) {
  std::map<int64_t, std::unique_ptr<Account> >::iterator it =
      accounts_.find(id);
  return it == accounts_.end() ? NULL : it->second.get();
}

Account* Repository::FindByPhone(const std::string& phone) {
  std::map<std::string, int64_t>::iterator it = phoneIndex_.find(phone);
  if (it == phoneIndex_.end()) return NULL;
  return FindAccount(it->second);
}

std::vector<Account*> Repository::Accounts() {
  std::vector<Account*> out;
  for (std::map<int64_t, std::unique_ptr<Account> >::iterator it =
           accounts_.begin();
       it != accounts_.end(); ++it) {
    out.push_back(it->second.get());
  }
  return out;
}

std::vector<Account*> Repository::AccountsByRole(Role role) {
  std::vector<Account*> out;
  std::vector<Account*> all = Accounts();
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i]->role == role) out.push_back(all[i]);
  }
  return out;
}

void Repository::PutActivity(const Activity& a) { activities_[a.activityId] =
    a; }

Activity* Repository::FindActivity(int64_t id) {
  std::map<int64_t, Activity>::iterator it = activities_.find(id);
  return it == activities_.end() ? NULL : &it->second;
}

std::vector<Activity*> Repository::Activities() {
  std::vector<Activity*> out;
  for (std::map<int64_t, Activity>::iterator it = activities_.begin();
       it != activities_.end(); ++it) {
    out.push_back(&it->second);
  }
  return out;
}

void Repository::PutSession(const ActivitySession& s) {
  sessions_[s.sessionId] = s;
}

ActivitySession* Repository::FindSession(int64_t id) {
  std::map<int64_t, ActivitySession>::iterator it = sessions_.find(id);
  return it == sessions_.end() ? NULL : &it->second;
}

std::vector<ActivitySession> Repository::SessionsOf(int64_t activityId) {
  std::vector<ActivitySession> out;
  for (std::map<int64_t, ActivitySession>::iterator it = sessions_.begin();
       it != sessions_.end(); ++it) {
    if (it->second.activityId == activityId) out.push_back(it->second);
  }
  std::sort(out.begin(), out.end(),
            [](const ActivitySession& a, const ActivitySession& b) {
              return a.beginTime < b.beginTime;
            });
  return out;
}

void Repository::PutTicketType(const TicketType& t) { tickets_[t.ticketTypeId]
    = t; }

TicketType* Repository::FindTicketType(int64_t id) {
  std::map<int64_t, TicketType>::iterator it = tickets_.find(id);
  return it == tickets_.end() ? NULL : &it->second;
}

std::vector<TicketType> Repository::TicketTypesOfSession(int64_t sessionId) {
  std::vector<TicketType> out;
  for (std::map<int64_t, TicketType>::iterator it = tickets_.begin();
       it != tickets_.end(); ++it) {
    if (it->second.sessionId == sessionId) out.push_back(it->second);
  }
  return out;
}

std::vector<TicketType> Repository::TicketTypesOfActivity(int64_t act) {
  std::vector<TicketType> out;
  for (std::map<int64_t, TicketType>::iterator it = tickets_.begin();
       it != tickets_.end(); ++it) {
    if (it->second.activityId == act) out.push_back(it->second);
  }
  return out;
}

bool Repository::InsertEnrollment(const Enrollment& e) {
  // REQ-020：幂等靠唯一约束，不靠"先查后插"。
  if (!e.requestToken.empty() && tokenIndex_.count(e.requestToken)) {
    return false;
  }
  enrollments_[e.enrollNo] = e;
  if (!e.requestToken.empty()) tokenIndex_[e.requestToken] = e.enrollNo;
  return true;
}

void Repository::PutEnrollment(const Enrollment& e) {
  enrollments_[e.enrollNo] = e;
  if (!e.requestToken.empty()) tokenIndex_[e.requestToken] = e.enrollNo;
}

Enrollment* Repository::FindEnrollment(const std::string& enrollNo) {
  std::map<std::string, Enrollment>::iterator it = enrollments_.find(enrollNo);
  return it == enrollments_.end() ? NULL : &it->second;
}

Enrollment* Repository::FindByToken(const std::string& requestToken) {
  std::map<std::string, std::string>::iterator it =
      tokenIndex_.find(requestToken);
  if (it == tokenIndex_.end()) return NULL;
  return FindEnrollment(it->second);
}

std::vector<Enrollment*> Repository::EnrollmentsOfParticipant(int64_t pid) {
  std::vector<Enrollment*> out;
  for (std::map<std::string, Enrollment>::iterator it = enrollments_.begin();
       it != enrollments_.end(); ++it) {
    if (it->second.participantId == pid) out.push_back(&it->second);
  }
  return out;
}

std::vector<Enrollment*> Repository::AllEnrollments() {
  std::vector<Enrollment*> out;
  for (std::map<std::string, Enrollment>::iterator it = enrollments_.begin();
       it != enrollments_.end(); ++it) {
    out.push_back(&it->second);
  }
  return out;
}

std::vector<Enrollment*> Repository::EnrollmentsOfActivity(int64_t act) {
  std::vector<Enrollment*> out;
  for (std::map<std::string, Enrollment>::iterator it = enrollments_.begin();
       it != enrollments_.end(); ++it) {
    if (it->second.activityId == act) out.push_back(&it->second);
  }
  return out;
}

std::vector<Enrollment*> Repository::EnrollmentsOfTicket(int64_t tid) {
  std::vector<Enrollment*> out;
  for (std::map<std::string, Enrollment>::iterator it = enrollments_.begin();
       it != enrollments_.end(); ++it) {
    if (it->second.ticketTypeId == tid) out.push_back(&it->second);
  }
  return out;
}

std::vector<Enrollment*> Repository::ActiveEnrollments(int64_t tid) {
  std::vector<Enrollment*> out;
  std::vector<Enrollment*> all = EnrollmentsOfTicket(tid);
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i]->occupiesQuota()) out.push_back(all[i]);
  }
  return out;
}

WaitlistQueue& Repository::QueueOf(int64_t ticketTypeId) {
  return queues_[ticketTypeId];
}

void Repository::PutRevokeRequest(const RevokeRequest& r) {
  for (size_t i = 0; i < revokes_.size(); ++i) {
    if (revokes_[i].id == r.id) {
      revokes_[i] = r;
      return;
    }
  }
  revokes_.push_back(r);
}

std::vector<RevokeRequest> Repository::RevokeRequests(bool pendingOnly) {
  std::vector<RevokeRequest> out;
  for (size_t i = 0; i < revokes_.size(); ++i) {
    if (!pendingOnly || revokes_[i].handleTime == 0) out.push_back(revokes_[i]);
  }
  return out;
}

RevokeRequest* Repository::FindRevokeRequest(int64_t id) {
  for (size_t i = 0; i < revokes_.size(); ++i) {
    if (revokes_[i].id == id) return &revokes_[i];
  }
  return NULL;
}

void Repository::PutExtension(const ExtensionRequest& r) {
  for (size_t i = 0; i < extensions_.size(); ++i) {
    if (extensions_[i].id == r.id) {
      extensions_[i] = r;
      return;
    }
  }
  extensions_.push_back(r);
}

std::vector<ExtensionRequest> Repository::Extensions(bool pendingOnly) {
  std::vector<ExtensionRequest> out;
  for (size_t i = 0; i < extensions_.size(); ++i) {
    if (!pendingOnly || extensions_[i].handleTime == 0) {
      out.push_back(extensions_[i]);
    }
  }
  return out;
}

void Repository::PutKeyChange(const KeyInfoChange& c) {
  for (size_t i = 0; i < keyChanges_.size(); ++i) {
    if (keyChanges_[i].id == c.id) {
      keyChanges_[i] = c;
      return;
    }
  }
  keyChanges_.push_back(c);
}

std::vector<KeyInfoChange> Repository::KeyChanges(bool pendingOnly) {
  std::vector<KeyInfoChange> out;
  for (size_t i = 0; i < keyChanges_.size(); ++i) {
    if (!pendingOnly || keyChanges_[i].handleTime == 0) {
      out.push_back(keyChanges_[i]);
    }
  }
  return out;
}

void Repository::PutQualification(const QualificationReview& q) {
  for (size_t i = 0; i < qualifications_.size(); ++i) {
    if (qualifications_[i].id == q.id) {
      qualifications_[i] = q;
      return;
    }
  }
  qualifications_.push_back(q);
}

std::vector<QualificationReview> Repository::Qualifications(bool pendingOnly) {
  std::vector<QualificationReview> out;
  for (size_t i = 0; i < qualifications_.size(); ++i) {
    if (!pendingOnly || qualifications_[i].handleTime == 0) {
      out.push_back(qualifications_[i]);
    }
  }
  return out;
}

void Repository::PutRefund(const RefundRecord& r) {
  for (size_t i = 0; i < refunds_.size(); ++i) {
    if (refunds_[i].enrollNo == r.enrollNo) {   // UK(enroll_no)
      refunds_[i] = r;
      return;
    }
  }
  refunds_.push_back(r);
}

std::vector<RefundRecord> Repository::Refunds(int64_t activityId,
                                             bool unmarkedOnly) {
  std::vector<RefundRecord> out;
  for (size_t i = 0; i < refunds_.size(); ++i) {
    if (activityId != 0 && refunds_[i].activityId != activityId) continue;
    if (unmarkedOnly && refunds_[i].marked) continue;
    out.push_back(refunds_[i]);
  }
  return out;
}

void Repository::PutSnapshot(const ExportSnapshot& s) {
  snapshots_[s.snapshotId] = s;
}

ExportSnapshot* Repository::FindSnapshot(const std::string& id) {
  std::map<std::string, ExportSnapshot>::iterator it = snapshots_.find(id);
  return it == snapshots_.end() ? NULL : &it->second;
}

std::vector<ExportSnapshot> Repository::Snapshots(int64_t activityId) {
  std::vector<ExportSnapshot> out;
  for (std::map<std::string, ExportSnapshot>::iterator it = snapshots_.begin();
       it != snapshots_.end(); ++it) {
    if (activityId == 0 || it->second.activityId == activityId) {
      out.push_back(it->second);
    }
  }
  return out;
}

void Repository::PutNotice(const Notice& n) { notices_[n.noticeId] = n; }

std::vector<Notice*> Repository::NoticesOf(int64_t userId, bool unreadOnly) {
  std::vector<Notice*> out;
  for (std::map<int64_t, Notice>::iterator it = notices_.begin();
       it != notices_.end(); ++it) {
    if (it->second.userId != userId) continue;
    if (unreadOnly && it->second.read) continue;
    out.push_back(&it->second);
  }
  return out;
}

void Repository::MarkNoticeRead(int64_t noticeId) {
  std::map<int64_t, Notice>::iterator it = notices_.find(noticeId);
  if (it != notices_.end()) it->second.read = true;
}

int64_t Repository::AppendLog(const LogEntry& entry) {
  if (logWriteBroken_) return -1;   // 供 REQ-032 演示：写日志失败
  LogEntry copy = entry;
  copy.logId = NextId("audit_log");
  logs_.push_back(copy);
  return copy.logId;
}

std::vector<LogEntry> Repository::QueryLogs(const std::string& type,
                                           const std::string& operatorName,
                                           int64_t activityId, int64_t from,
                                           int64_t to) const {
  std::vector<LogEntry> out;
  for (size_t i = 0; i < logs_.size(); ++i) {
    const LogEntry& e = logs_[i];
    if (!type.empty() && type != "全"
        "部" && type != LogTypeName(e.type)) continue;
    if (!operatorName.empty() && operatorName != "全部") {
      Account* a = const_cast<Repository*>(this)->FindAccount(e.operatorId);
      std::string name = a == NULL ? "系统" : a->displayName;
      if (name != operatorName && str::ToLower(name) !=
                                      str::ToLower(operatorName)) {
        continue;
      }
    }
    if (activityId != 0) {
      std::ostringstream want;
      want << activityId;
      if (e.objectId.find(want.str()) == std::string::npos) continue;
    }
    if (from != 0 && e.happenTime < from) continue;
    if (to != 0 && e.happenTime > to) continue;
    out.push_back(e);
  }
  return out;
}

TicketCounters Repository::Counters(int64_t ticketTypeId) {
  TicketCounters c;
  TicketType* t = FindTicketType(ticketTypeId);
  if (t != NULL) {
    c.total = t->totalCount;
    c.remaining = t->remainingCount;
  }
  std::vector<Enrollment*> all = EnrollmentsOfTicket(ticketTypeId);
  for (size_t i = 0; i < all.size(); ++i) {
    switch (all[i]->status) {
      case ENR_CONFIRMED: c.confirmed += all[i]->quantity; break;
      case ENR_CHECKED_IN:
        c.confirmed += all[i]->quantity;
        c.checkedIn += all[i]->quantity;
        break;
      case ENR_ABSENT:
        c.confirmed += all[i]->quantity;
        c.absent += all[i]->quantity;
        break;
      case ENR_PENDING_PAYMENT: c.pendingPay += all[i]->quantity; break;
      case ENR_REPLACEMENT_PENDING:
        c.replacementPending += all[i]->quantity;
        break;
      case ENR_WAITLISTED: c.waitlisted += all[i]->quantity; break;
      case ENR_WAITLIST_CLOSED: c.waitlistClosed += all[i]->quantity; break;
      case ENR_CANCELED: c.canceled += all[i]->quantity; break;
      case ENR_REFUNDED: c.refunded += all[i]->quantity; break;
    }
  }
  return c;
}

bool Repository::Reconcile(int64_t ticketTypeId, TicketCounters* out,
                          int* residual) {
  TicketCounters c = Counters(ticketTypeId);
  int r = CapacityRule::Residual(c.total, c.remaining, c.confirmed,
                                c.pendingPay, c.replacementPending);
  if (out != NULL) *out = c;
  if (residual != NULL) *residual = r;
  return r == 0;
}

void Repository::SetRemaining(int64_t ticketTypeId, int remaining) {
  TicketType* t = FindTicketType(ticketTypeId);
  if (t != NULL) t->remainingCount = remaining;
}

std::mutex& Repository::LockFor(int64_t ticketTypeId) {
  std::map<int64_t, std::unique_ptr<std::mutex> >::iterator it =
      locks_.find(ticketTypeId);
  if (it == locks_.end()) {
    locks_[ticketTypeId].reset(new std::mutex());
    return *locks_[ticketTypeId];
  }
  return *it->second;
}

void Repository::ClearAll() {
  accounts_.clear();
  phoneIndex_.clear();
  activities_.clear();
  sessions_.clear();
  tickets_.clear();
  enrollments_.clear();
  tokenIndex_.clear();
  queues_.clear();
  revokes_.clear();
  extensions_.clear();
  keyChanges_.clear();
  qualifications_.clear();
  refunds_.clear();
  snapshots_.clear();
  notices_.clear();
  logs_.clear();
  sequences_.clear();
}

bool Repository::HasSavedData(const std::string& dir) const {
  std::ifstream is((dir + "/enrollment.csv").c_str());
  return is.good();
}
