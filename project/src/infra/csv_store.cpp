// 仓储的 CSV 落盘与读回（基础设施层的"持久化仓储"组件）
// 。
// 每张业务表一个文件，列名与 schema.sql 的字段名一一对应
// ；枚举存整数码，
// 读回时还原。原型阶段用文件代替 MySQL，重启后数据还在
// ，实验四可以直接
// 在这份数据上跑测试。
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "infra/store.h"

namespace {

typedef std::vector<std::vector<std::string> > Rows;

std::string I(int64_t v) {
  std::ostringstream os;
  os << v;
  return os.str();
}

std::string Flag(bool v) { return v ? "1" : "0"; }

// 原型用分号分隔，字段内出现分号或换行一律替换为空
// 格，这样不需要实现引号转义，代价见报告第 4 章。
std::string Text(const std::string& v) {
  std::string out = v;
  for (size_t i = 0; i < out.size(); ++i) {
    if (out[i] == ';' || out[i] == '\n' || out[i] == '\r') out[i] = ' ';
  }
  return out;
}

bool WriteTable(const std::string& path, const std::string& header,
                const Rows& rows) {
  std::ofstream out(path.c_str());
  if (!out.good()) return false;
  out << header << "\n";
  for (size_t r = 0; r < rows.size(); ++r) {
    out << str::Join(rows[r], ";") << "\n";
  }
  return true;
}

bool ReadTable(const std::string& path, Rows* rows) {
  std::ifstream in(path.c_str());
  if (!in.good()) return false;
  std::string line;
  std::getline(in, line);   // 跳过表头
  while (std::getline(in, line)) {
    if (str::Trim(line).empty()) continue;
    rows->push_back(str::Split(line, ';'));
  }
  return true;
}

std::string Col(const std::vector<std::string>& f, size_t i) {
  return i < f.size() ? f[i] : "";
}

int64_t Num(const std::vector<std::string>& f, size_t i) {
  int64_t v = 0;
  str::ParseLong(Col(f, i), &v);
  return v;
}

int Int(const std::vector<std::string>& f, size_t i) {
  int v = 0;
  str::ParseInt(Col(f, i), &v);
  return v;
}

bool FlagOf(const std::vector<std::string>& f, size_t i) {
  return Col(f, i) == "1";
}

}  // namespace

bool Repository::SaveAll(const std::string& dir) const {
  const std::string base = dir + "/";

  Rows accounts;
  for (std::map<int64_t, std::unique_ptr<Account> >::const_iterator it =
           accounts_.begin();
       it != accounts_.end(); ++it) {
    const Account* a = it->second.get();
    std::string club;
    int qual = 0;
    int64_t auth = 0;
    if (a->role == ROLE_ORGANIZER) {
      club = static_cast<const Organizer*>(a)->club;
      qual = static_cast<const Organizer*>(a)->qualification;
    } else if (a->role == ROLE_TICKET_CHECKER) {
      auth = static_cast<const TicketChecker*>(a)->authorizedActivityId;
    }
    std::vector<std::string> c;
    c.push_back(I(a->accountId));
    c.push_back(a->phone);
    c.push_back(Text(a->displayName));
    c.push_back(I(a->role));
    c.push_back(a->passwordHash);
    c.push_back(a->passwordSalt);
    c.push_back(I(a->failedAttempts));
    c.push_back(I(a->lockedUntil));
    c.push_back(Flag(a->enabled));
    c.push_back(Text(club));
    c.push_back(I(qual));
    c.push_back(I(auth));
    accounts.push_back(c);
  }
  if (!WriteTable(base + "account.csv",
                  "account_id;phone;name;role;password_hash;password_salt;"
                  "failed_attempts;locked_until;enabled;club;qualification;"
                  "authorized_activity", accounts)) {
    return false;
  }

  Rows acts;
  for (std::map<int64_t, Activity>::const_iterator it = activities_.begin();
       it != activities_.end(); ++it) {
    const Activity& a = it->second;
    std::vector<std::string> c;
    c.push_back(I(a.activityId)); c.push_back(I(a.organizerId));
    c.push_back(Text(a.title)); c.push_back(Text(a.category));
    c.push_back(Text(a.club)); c.push_back(Text(a.campus));
    c.push_back(Text(a.intro)); c.push_back(I(a.status));
    c.push_back(I(a.enrollStartTime)); c.push_back(I(a.enrollEndTime));
    c.push_back(I(a.version)); c.push_back(Flag(a.replacementEnabled));
    acts.push_back(c);
  }
  if (!WriteTable(base + "activity.csv",
                  "activity_id;organizer_id;title;category;club;campus;intro;"
                  "status;enroll_start_time;enroll_end_time;version;"
                  "replacement_enabled", acts)) {
    return false;
  }

  Rows sess;
  for (std::map<int64_t, ActivitySession>::const_iterator it =
           sessions_.begin();
       it != sessions_.end(); ++it) {
    const ActivitySession& s = it->second;
    std::vector<std::string> c;
    c.push_back(I(s.sessionId)); c.push_back(I(s.activityId));
    c.push_back(I(s.seqNo)); c.push_back(I(s.beginTime));
    c.push_back(I(s.endTime)); c.push_back(Text(s.venue));
    sess.push_back(c);
  }
  if (!WriteTable(base + "activity_session.csv",
                  "session_id;activity_id;seq_no;begin_time;end_time;venue",
                  sess)) {
    return false;
  }

  Rows tickets;
  for (std::map<int64_t, TicketType>::const_iterator it = tickets_.begin();
       it != tickets_.end(); ++it) {
    const TicketType& t = it->second;
    std::vector<std::string> c;
    c.push_back(I(t.ticketTypeId)); c.push_back(I(t.sessionId));
    c.push_back(I(t.activityId)); c.push_back(Text(t.name));
    c.push_back(I(t.totalCount)); c.push_back(I(t.remainingCount));
    c.push_back(I(t.price)); c.push_back(I(t.perUserLimit));
    c.push_back(Flag(t.stopped)); c.push_back(Flag(t.freeTicket));
    c.push_back(I(t.version)); c.push_back(Flag(t.holdForManualCheck));
    tickets.push_back(c);
  }
  if (!WriteTable(base + "ticket_type.csv",
                  "ticket_type_id;session_id;activity_id;name;total_count;"
                  "remaining_count;price;per_user_limit;stopped;free_ticket;"
                  "version;hold_for_manual_check", tickets)) {
    return false;
  }

  Rows enr;
  for (std::map<std::string, Enrollment>::const_iterator it =
           enrollments_.begin();
       it != enrollments_.end(); ++it) {
    const Enrollment& e = it->second;
    std::vector<std::string> c;
    c.push_back(e.enrollNo); c.push_back(I(e.activityId));
    c.push_back(I(e.sessionId)); c.push_back(I(e.ticketTypeId));
    c.push_back(I(e.participantId)); c.push_back(Text(e.participantName));
    c.push_back(e.participantPhone); c.push_back(I(e.status));
    c.push_back(I(e.quantity)); c.push_back(I(e.paidAmount));
    c.push_back(e.requestToken); c.push_back(I(e.pageVersion));
    c.push_back(I(e.submitTime)); c.push_back(I(e.cancelTime));
    c.push_back(I(e.checkinTime)); c.push_back(I(e.checkinOperatorId));
    c.push_back(I(e.notifyTime)); c.push_back(I(e.overdueTimes));
    c.push_back(e.entryCode); c.push_back(Text(e.cancelReason));
    enr.push_back(c);
  }
  if (!WriteTable(base + "enrollment.csv",
                  "enroll_no;activity_id;session_id;ticket_type_id;"
                  "participant_id;participant_name;participant_phone;status;"
                  "quantity;paid_amount;request_token;page_version;submit_time;"
                  "cancel_time;checkin_time;checkin_operator_id;notify_time;"
                  "overdue_times;entry_code;cancel_reason", enr)) {
    return false;
  }

  Rows wl;
  for (std::map<int64_t, WaitlistQueue>::const_iterator it = queues_.begin();
       it != queues_.end(); ++it) {
    const WaitlistQueue& q = it->second;
    for (size_t i = 0; i < q.order().size(); ++i) {
      std::vector<std::string> c;
      c.push_back(q.order()[i]); c.push_back(I(it->first));
      c.push_back(I(static_cast<int64_t>(i) + 1));
      c.push_back(Flag(q.closed()));
      wl.push_back(c);
    }
  }
  if (!WriteTable(base + "waitlist_position.csv",
                  "enroll_no;ticket_type_id;position;queue_closed", wl)) {
    return false;
  }

  Rows rv;
  for (size_t i = 0; i < revokes_.size(); ++i) {
    const RevokeRequest& r = revokes_[i];
    std::vector<std::string> c;
    c.push_back(I(r.id)); c.push_back(r.enrollNo); c.push_back(I(r.activityId));
    c.push_back(I(r.applicantId)); c.push_back(I(r.adminId));
    c.push_back(Text(r.reason)); c.push_back(I(r.result));
    c.push_back(Flag(r.executed)); c.push_back(I(r.applyTime));
    c.push_back(I(r.handleTime));
    rv.push_back(c);
  }
  WriteTable(base + "revoke_request.csv",
             "id;enroll_no;activity_id;applicant_id;admin_id;reason;result;"
             "executed;apply_time;handle_time", rv);

  Rows ex;
  for (size_t i = 0; i < extensions_.size(); ++i) {
    const ExtensionRequest& r = extensions_[i];
    std::vector<std::string> c;
    c.push_back(I(r.id)); c.push_back(I(r.activityId));
    c.push_back(I(r.applicantId)); c.push_back(I(r.newDeadline));
    c.push_back(Text(r.reason)); c.push_back(I(r.result));
    c.push_back(I(r.applyTime)); c.push_back(I(r.handleTime));
    ex.push_back(c);
  }
  WriteTable(base + "extension_request.csv",
             "id;activity_id;applicant_id;new_deadline;reason;result;"
             "apply_time;handle_time", ex);

  Rows kc;
  for (size_t i = 0; i < keyChanges_.size(); ++i) {
    const KeyInfoChange& c0 = keyChanges_[i];
    std::vector<std::string> c;
    c.push_back(I(c0.id)); c.push_back(I(c0.activityId));
    c.push_back(Text(c0.field)); c.push_back(Text(c0.oldValue));
    c.push_back(Text(c0.newValue)); c.push_back(Flag(c0.critical));
    c.push_back(I(c0.result)); c.push_back(I(c0.submitTime));
    c.push_back(I(c0.handleTime));
    kc.push_back(c);
  }
  WriteTable(base + "key_info_change.csv",
             "id;activity_id;field_name;old_value;new_value;critical;result;"
             "submit_time;handle_time", kc);

  Rows qr;
  for (size_t i = 0; i < qualifications_.size(); ++i) {
    const QualificationReview& q = qualifications_[i];
    std::vector<std::string> c;
    c.push_back(I(q.id)); c.push_back(I(q.organizerId));
    c.push_back(Text(q.materials)); c.push_back(I(q.result));
    c.push_back(Text(q.reason)); c.push_back(I(q.submitTime));
    c.push_back(I(q.handleTime));
    qr.push_back(c);
  }
  WriteTable(base + "qualification_review.csv",
             "id;organizer_id;materials;result;reason;submit_time;handle_time",
             qr);

  Rows rf;
  for (size_t i = 0; i < refunds_.size(); ++i) {
    const RefundRecord& r = refunds_[i];
    std::vector<std::string> c;
    c.push_back(I(r.id)); c.push_back(r.enrollNo); c.push_back(I(r.activityId));
    c.push_back(I(r.amount)); c.push_back(Flag(r.marked));
    c.push_back(I(r.createTime)); c.push_back(I(r.markTime));
    rf.push_back(c);
  }
  WriteTable(base + "refund_list.csv",
             "id;enroll_no;activity_id;amount;marked;create_time;mark_tim"
                 "e", rf);

  Rows sn;
  for (std::map<std::string, ExportSnapshot>::const_iterator it =
           snapshots_.begin();
       it != snapshots_.end(); ++it) {
    const ExportSnapshot& s = it->second;
    std::vector<std::string> c;
    c.push_back(s.snapshotId); c.push_back(I(s.activityId));
    c.push_back(I(s.requesterId)); c.push_back(I(s.dataTimePoint));
    c.push_back(I(s.downloadExpireTime)); c.push_back(I(s.rowCount));
    c.push_back(Text(s.filterDesc)); c.push_back(Text(s.filePath));
    sn.push_back(c);
  }
  WriteTable(base + "export_snapshot.csv",
             "snapshot_id;activity_id;requester_id;data_time_point;"
             "download_expire_time;row_count;filter_desc;file_path", sn);

  Rows nt;
  for (std::map<int64_t, Notice>::const_iterator it = notices_.begin();
       it != notices_.end(); ++it) {
    const Notice& n = it->second;
    std::vector<std::string> c;
    c.push_back(I(n.noticeId)); c.push_back(I(n.userId));
        c.push_back(I(n.type));
    c.push_back(Text(n.title)); c.push_back(Text(n.body));
    c.push_back(I(n.createTime)); c.push_back(Flag(n.read));
    nt.push_back(c);
  }
  WriteTable(base + "notice.csv",
             "notice_id;user_id;type;title;body;create_time;read_flag", nt);

  Rows lg;
  for (size_t i = 0; i < logs_.size(); ++i) {
    const LogEntry& e = logs_[i];
    std::vector<std::string> c;
    c.push_back(I(e.logId)); c.push_back(I(e.type));
    c.push_back(I(e.operatorId)); c.push_back(Text(e.objectId));
    c.push_back(Text(e.result)); c.push_back(Text(e.detail));
    c.push_back(I(e.happenTime));
    lg.push_back(c);
  }
  WriteTable(base + "audit_log.csv",
             "log_id;type;operator_id;object_id;result;detail;happen_time", lg);

  Rows seq;
  for (std::map<std::string, int64_t>::const_iterator it = sequences_.begin();
       it != sequences_.end(); ++it) {
    std::vector<std::string> c;
    c.push_back(it->first); c.push_back(I(it->second));
    seq.push_back(c);
  }
  return WriteTable(base + "sequences.csv", "table_name;next_value", seq);
}

bool Repository::LoadAll(const std::string& dir) {
  ClearAll();
  dataDir_ = dir;
  const std::string base = dir + "/";
  Rows rows;

  if (!ReadTable(base + "account.csv", &rows)) return false;
  for (size_t i = 0; i < rows.size(); ++i) {
    const std::vector<std::string>& f = rows[i];
    int role = Int(f, 3);
    Account* a = NULL;
    if (role == ROLE_ORGANIZER) {
      a = new Organizer();
    } else if (role == ROLE_TICKET_CHECKER) {
      a = new TicketChecker();
    } else if (role == ROLE_ADMIN) {
      a = new Admin();
    } else {
      a = new Participant();
    }
    a->accountId = Num(f, 0);
    a->phone = Col(f, 1);
    a->displayName = Col(f, 2);
    a->role = static_cast<Role>(role);
    a->passwordHash = Col(f, 4);
    a->passwordSalt = Col(f, 5);
    a->failedAttempts = Int(f, 6);
    a->lockedUntil = Num(f, 7);
    a->enabled = FlagOf(f, 8);
    if (role == ROLE_ORGANIZER) {
      static_cast<Organizer*>(a)->club = Col(f, 9);
      static_cast<Organizer*>(a)->qualification =
          static_cast<QualificationStatus>(Int(f, 10));
    }
    if (role == ROLE_TICKET_CHECKER) {
      static_cast<TicketChecker*>(a)->authorizedActivityId = Num(f, 11);
    }
    AddAccount(a);
  }

  rows.clear();
  if (ReadTable(base + "activity.csv", &rows)) {
    for (size_t i = 0; i < rows.size(); ++i) {
      const std::vector<std::string>& f = rows[i];
      Activity a;
      a.activityId = Num(f, 0);
      a.organizerId = Num(f, 1);
      a.title = Col(f, 2);
      a.category = Col(f, 3);
      a.club = Col(f, 4);
      a.campus = Col(f, 5);
      a.intro = Col(f, 6);
      a.status = static_cast<ActivityStatus>(Int(f, 7));
      a.enrollStartTime = Num(f, 8);
      a.enrollEndTime = Num(f, 9);
      a.version = Int(f, 10);
      a.replacementEnabled = FlagOf(f, 11);
      PutActivity(a);
    }
  }

  rows.clear();
  if (ReadTable(base + "activity_session.csv", &rows)) {
    for (size_t i = 0; i < rows.size(); ++i) {
      const std::vector<std::string>& f = rows[i];
      ActivitySession s;
      s.sessionId = Num(f, 0);
      s.activityId = Num(f, 1);
      s.seqNo = Int(f, 2);
      s.beginTime = Num(f, 3);
      s.endTime = Num(f, 4);
      s.venue = Col(f, 5);
      PutSession(s);
    }
  }

  rows.clear();
  if (ReadTable(base + "ticket_type.csv", &rows)) {
    for (size_t i = 0; i < rows.size(); ++i) {
      const std::vector<std::string>& f = rows[i];
      TicketType t;
      t.ticketTypeId = Num(f, 0);
      t.sessionId = Num(f, 1);
      t.activityId = Num(f, 2);
      t.name = Col(f, 3);
      t.totalCount = Int(f, 4);
      t.remainingCount = Int(f, 5);
      t.price = Num(f, 6);
      t.perUserLimit = Int(f, 7);
      t.stopped = FlagOf(f, 8);
      t.freeTicket = FlagOf(f, 9);
      t.version = Int(f, 10);
      t.holdForManualCheck = FlagOf(f, 11);
      PutTicketType(t);
    }
  }

  rows.clear();
  if (ReadTable(base + "enrollment.csv", &rows)) {
    for (size_t i = 0; i < rows.size(); ++i) {
      const std::vector<std::string>& f = rows[i];
      Enrollment e;
      e.enrollNo = Col(f, 0);
      e.activityId = Num(f, 1);
      e.sessionId = Num(f, 2);
      e.ticketTypeId = Num(f, 3);
      e.participantId = Num(f, 4);
      e.participantName = Col(f, 5);
      e.participantPhone = Col(f, 6);
      e.status = static_cast<EnrollmentStatus>(Int(f, 7));
      e.quantity = Int(f, 8);
      e.paidAmount = Num(f, 9);
      e.requestToken = Col(f, 10);
      e.pageVersion = Int(f, 11);
      e.submitTime = Num(f, 12);
      e.cancelTime = Num(f, 13);
      e.checkinTime = Num(f, 14);
      e.checkinOperatorId = Num(f, 15);
      e.notifyTime = Num(f, 16);
      e.overdueTimes = Int(f, 17);
      e.entryCode = Col(f, 18);
      e.cancelReason = Col(f, 19);
      PutEnrollment(e);
    }
  }

  rows.clear();
  if (ReadTable(base + "waitlist_position.csv", &rows)) {
    for (size_t i = 0; i < rows.size(); ++i) {
      const std::vector<std::string>& f = rows[i];
      WaitlistQueue& q = QueueOf(Num(f, 1));
      std::string no = Col(f, 0);
      if (q.PositionOf(no) == 0) q.orderForLoad(no);
      if (FlagOf(f, 3)) q.close();
    }
  }

  rows.clear();
  if (ReadTable(base + "audit_log.csv", &rows)) {
    for (size_t i = 0; i < rows.size(); ++i) {
      const std::vector<std::string>& f = rows[i];
      LogEntry e;
      e.logId = Num(f, 0);
      e.type = static_cast<LogType>(Int(f, 1));
      e.operatorId = Num(f, 2);
      e.objectId = Col(f, 3);
      e.result = Col(f, 4);
      e.detail = Col(f, 5);
      e.happenTime = Num(f, 6);
      logs_.push_back(e);
      if (e.logId > sequences_["audit_log"]) sequences_["audit_log"] = e.logId;
    }
  }

  rows.clear();
  if (ReadTable(base + "sequences.csv", &rows)) {
    for (size_t i = 0; i < rows.size(); ++i) {
      sequences_[Col(rows[i], 0)] = Num(rows[i], 1);
    }
  }
  return true;
}
