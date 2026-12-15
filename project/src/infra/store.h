// 基础设施层（实验二包图第⑤层）：仓储、事务与行锁、
// 快照文件存储。
// 表结构照实验二表 7 的 14 张表建，字段名保持 snake_case 与
// 建表语句一致；
// 原型阶段用内存表 + CSV 落盘代替 MySQL（见报告 1.2
// 节的取舍说明）。
#ifndef SRC_INFRA_STORE_H_
#define SRC_INFRA_STORE_H_

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "domain/domain.h"

// 一张票种上的统计结果，界面9 与对账都用它。
struct TicketCounters {
  int total;
  int remaining;
  int confirmed;        //
      // 已确认（含已签到，签到不改名额占用）
  int pendingPay;
  int replacementPending;
  int waitlisted;
  int waitlistClosed;
  int checkedIn;
  int absent;
  int canceled;
  int refunded;
  TicketCounters() { clear(); }
  int effectiveOccupancy() const {
    return confirmed + pendingPay + replacementPending;
  }

 private:
  void clear();
};

// 单票种行锁 + 撤销日志式事务。
// REQ-019 要求名额扣减与记录写入在一个事务里；REQ-032 要求
// 中断后不残留
// "扣了名额没记录"的中间状态。这里用"先记快照、失败即
// 回滚"实现同样的语义，
// 并用每票种一把互斥锁复现 SELECT ... FOR UPDATE 的串行化效果
// 。
class Transaction {
 public:
  Transaction(class Repository* repo, int64_t ticketTypeId,
              const std::string& label);
  ~Transaction();

  // 把一条报名记录的当前值记入撤销日志，回滚时还原
  void TrackEnrollment(const std::string& enrollNo);
  // 事务内新建的记录：回滚时要整条删掉，否则会出现"有
  // 记录未扣名额"
  void TrackNewEnrollment(const std::string& enrollNo);
  // 修改名额（同事务内），失败时由回滚还原
  void ChangeQuota(int delta);
  // 标记本次事务写日志失败，用于演示 REQ-032 的回滚路径
  void SimulateLogWriteFailure(bool on) { logFails_ = on; }

  bool Commit();
  void Rollback();
  bool committed() const { return committed_; }
  bool rolledBack() const { return rolledBack_; }

 private:
  Repository* repo_;
  int64_t ticketTypeId_;
  std::string label_;
  int quotaDelta_;
  bool logFails_;
  bool finished_;
  bool committed_;
  bool rolledBack_;
  int savedRemaining_;
  std::map<std::string, Enrollment> savedEnrollments_;
  std::vector<std::string> newEnrollments_;
};

// 仓储：14 张表的内存形态 + CSV 落盘。
class Repository {
 public:
  static Repository& Instance();

  // ---------- 账号 account ----------
  bool AddAccount(Account* account);           // UK(phone)
  Account* FindAccount(int64_t id);
  Account* FindByPhone(const std::string& phone);
  std::vector<Account*> Accounts();
  std::vector<Account*> AccountsByRole(Role role);

  // ---------- 活动 activity / 场次 / 票种 ----------
  void PutActivity(const Activity& a);
  Activity* FindActivity(int64_t id);
  std::vector<Activity*> Activities();
  void PutSession(const ActivitySession& s);
  ActivitySession* FindSession(int64_t id);
  std::vector<ActivitySession> SessionsOf(int64_t activityId);
  void PutTicketType(const TicketType& t);
  TicketType* FindTicketType(int64_t id);
  std::vector<TicketType> TicketTypesOfSession(int64_t sessionId);
  std::vector<TicketType> TicketTypesOfActivity(int64_t activityId);

  // ---------- 报名 enrollment（UK(request_token)） ----------
  bool InsertEnrollment(const Enrollment& e);   // token 冲突返回 false
  void PutEnrollment(const Enrollment& e);      //
      // 覆盖写，供状态更新用
  void EraseEnrollment(const std::string& enrollNo);  // 事务回滚用
  Enrollment* FindEnrollment(const std::string& enrollNo);
  Enrollment* FindByToken(const std::string& requestToken);
  std::vector<Enrollment*> EnrollmentsOfParticipant(int64_t pid);
  std::vector<Enrollment*> EnrollmentsOfActivity(int64_t activityId);
  std::vector<Enrollment*> AllEnrollments();
  std::vector<Enrollment*> EnrollmentsOfTicket(int64_t ticketTypeId);
  std::vector<Enrollment*> ActiveEnrollments(int64_t ticketTypeId);

  // ---------- 候补队列 waitlist_position ----------
  WaitlistQueue& QueueOf(int64_t ticketTypeId);

  // ---------- 审批与名单类 ----------
  void PutRevokeRequest(const RevokeRequest& r);
  std::vector<RevokeRequest> RevokeRequests(bool pendingOnly);
  RevokeRequest* FindRevokeRequest(int64_t id);
  void PutExtension(const ExtensionRequest& r);
  std::vector<ExtensionRequest> Extensions(bool pendingOnly);
  void PutKeyChange(const KeyInfoChange& c);
  std::vector<KeyInfoChange> KeyChanges(bool pendingOnly);
  void PutQualification(const QualificationReview& q);
  std::vector<QualificationReview> Qualifications(bool pendingOnly);
  void PutRefund(const RefundRecord& r);
  std::vector<RefundRecord> Refunds(int64_t activityId, bool unmarkedOnly);

  // ---------- 快照与通知 ----------
  void PutSnapshot(const ExportSnapshot& s);
  ExportSnapshot* FindSnapshot(const std::string& id);
  std::vector<ExportSnapshot> Snapshots(int64_t activityId);
  void PutNotice(const Notice& n);
  std::vector<Notice*> NoticesOf(int64_t userId, bool unreadOnly);
  void MarkNoticeRead(int64_t noticeId);

  // ---------- 日志 audit_log：只追加，无修改删除接口 ----------
  int64_t AppendLog(const LogEntry& entry);
  std::vector<LogEntry> QueryLogs(const std::string& type,
                                  const std::string& operatorName,
                                  int64_t activityId, int64_t from,
                                  int64_t to) const;
  size_t LogCount() const { return logs_.size(); }
  // 日志写入失败注入（演示 REQ-032）
  void BreakLogWrite(bool on) { logWriteBroken_ = on; }
  bool LogWriteBroken() const { return logWriteBroken_; }

  // ---------- 主键与标识生成 ----------
  int64_t NextId(const std::string& table);
  std::string NextEnrollNo();
  std::string NextToken();
  std::string NextSnapshotId();

  // ---------- 统计与守恒 ----------
  TicketCounters Counters(int64_t ticketTypeId);
  bool Reconcile(int64_t ticketTypeId, TicketCounters* out, int* residual);
  // 撤销签到后状态回退不改名额（REQ-011），这里给事务外
  // 用的直接改值
  void SetRemaining(int64_t ticketTypeId, int remaining);

  // ---------- 行锁 ----------
  std::mutex& LockFor(int64_t ticketTypeId);

  // ---------- 持久化 ----------
  bool SaveAll(const std::string& dir) const;
  bool LoadAll(const std::string& dir);
  bool HasSavedData(const std::string& dir) const;
  std::string dataDir() const { return dataDir_; }
  void SetDataDir(const std::string& dir) { dataDir_ = dir; }
  void ClearAll();

 private:
  Repository();
  ~Repository();
  std::string CsvPath(const std::string& table) const;

  std::map<int64_t, std::unique_ptr<Account> > accounts_;
  std::map<std::string, int64_t> phoneIndex_;
  std::map<int64_t, Activity> activities_;
  std::map<int64_t, ActivitySession> sessions_;
  std::map<int64_t, TicketType> tickets_;
  std::map<std::string, Enrollment> enrollments_;
  std::map<std::string, std::string> tokenIndex_;
  std::map<int64_t, WaitlistQueue> queues_;
  std::vector<RevokeRequest> revokes_;
  std::vector<ExtensionRequest> extensions_;
  std::vector<KeyInfoChange> keyChanges_;
  std::vector<QualificationReview> qualifications_;
  std::vector<RefundRecord> refunds_;
  std::map<std::string, ExportSnapshot> snapshots_;
  std::map<int64_t, Notice> notices_;
  std::vector<LogEntry> logs_;
  std::map<std::string, int64_t> sequences_;
  std::map<int64_t, std::unique_ptr<std::mutex> > locks_;
  bool logWriteBroken_;
  std::string dataDir_;
};

#endif  // SRC_INFRA_STORE_H_
