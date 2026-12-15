// 领域层（实验二包图第④层）：实体、状态机、名额规则
// 与候补队列。
// 类名、成员名与方法名照抄 UML类图.png，方便逐字段回查设
// 计：
//   Account(accountId, phone, passwordHash, lockedUntil) verifyPassword()
//   TicketType(totalCount, remainingCount, price, perUserLimit, stopped)
//   Enrollment(enrollNo, status, paidAmount, requestToken, pageVersion,
//              checkinTime)
// 字段命名保留设计图里的小驼峰，不改成 Google 的下划
// 线风格，理由见报告 2.5 节。
#ifndef SRC_DOMAIN_DOMAIN_H_
#define SRC_DOMAIN_DOMAIN_H_

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "common/common.h"

// 账号与四类角色（REQ-001、002、025、028）
class Account {
 public:
  Account();
  Account(int64_t id, const std::string& phone, const std::string& name,
          Role role);
  virtual ~Account() {}

  virtual bool verifyPassword(const std::string& plain) const;

  // 登录失败累计与锁定（REQ-028）：连续 kMaxLoginFailures 次锁
  // 定
  // kLockMinutes 分钟，锁定期间拒绝登录但不透露口令是否正
  // 确。
  bool OnLoginFailed();
  void OnLoginSucceeded();
  bool IsLocked(int64_t nowSeconds) const;
  int LockRemainingMinutes(int64_t nowSeconds) const;
  void Unlock();          // 仅管理员可调用（界面1 的解锁入口）
  void SetPasswordHash(const std::string& hash) { passwordHash = hash; }

  int64_t accountId;
  std::string phone;
  std::string displayName;
  Role role;
  std::string passwordHash;
  std::string passwordSalt;  // 类图上没有这个字段，实现时按REQ-028 补加盐
  int failedAttempts;
  int64_t lockedUntil;   // 0 表示未锁定
  bool enabled;
};

class Participant : public Account {
 public:
  Participant();
  Participant(int64_t id, const std::string& phone, const std::string& name);
};

class Organizer : public Account {
 public:
  Organizer();
  Organizer(int64_t id, const std::string& phone, const std::string& name);
  // 组织者所属社团，活动列表按主办社团过滤（REQ-006）
  std::string club;
  // 类图 Organizer.qualification：待审核与已驳回不能创建活动（REQ-025）
  QualificationStatus qualification;
  bool canCreateActivity() const {
    return qualification == QUAL_APPROVED;
  }
};

class TicketChecker : public Account {
 public:
  TicketChecker();
  TicketChecker(int64_t id, const std::string& phone, const std::string& name,
                int64_t authorizedActivity);
  // 检票授权按活动生效（REQ-025、表 2 的 checkin_grant）
  int64_t authorizedActivityId;
};

class Admin : public Account {
 public:
  Admin();
  Admin(int64_t id, const std::string& phone, const std::string& name);
};

// 场次与票种（REQ-005、007、019、022）
class TicketType {
 public:
  TicketType();
  TicketType(int64_t id, int64_t sessionId, const std::string& name,
             int totalCount, int64_t price, int perUserLimit,
             bool freeTicket);

  bool isSoldOut() const { return remainingCount <= 0; }
  bool saleOpen() const { return !stopped; }
  // 有效占用 = 已确认 + 待支付 + 递补待确认（REQ-022 的下限
  // 依据）
  int effectiveOccupancy() const { return effectiveOccupancy_; }
  void SetEffectiveOccupancy(int n) { effectiveOccupancy_ = n; }
  // 候补人数，界面3 与界面9 都要显示
  int waitlistCount() const { return waitlistCount_; }
  void SetWaitlistCount(int n) { waitlistCount_ = n; }

  int64_t ticketTypeId;
  int64_t sessionId;
  int64_t activityId;      // 冗余一层，导出与统计少一次关联
  std::string name;
  int totalCount;
  int remainingCount;
  int64_t price;           // 单位：分；DECIMAL(10,2) 的整数化存储
  int perUserLimit;
  bool stopped;
  bool freeTicket;
  int version;               // REQ-023 票种上的版本号
  // 守恒校验发现不一致时置位，禁止新报名（REQ-032）
  bool holdForManualCheck;

 private:
  int effectiveOccupancy_;
  int waitlistCount_;
};

class ActivitySession {
 public:
  ActivitySession();
  ActivitySession(int64_t id, int64_t activityId, int seqNo,
                  int64_t beginTime, int64_t endTime,
                  const std::string& venue);

  int64_t sessionId;
  int64_t activityId;
  int seqNo;                 // UK(activity_id, seq_no)
  int64_t beginTime;
  int64_t endTime;
  std::string venue;
  // 票种按表 7 独立存储（UK(session_id, name)），由仓储按 session_id 取，
  // 不在实体里挂集合，避免与关系表两套口径。
};

class Activity {
 public:
  Activity();
  Activity(int64_t id, int64_t organizerId, const std::string& title,
           const std::string& category, const std::string& club,
           const std::string& campus, int64_t enrollStartTime,
           int64_t enrollEndTime);

  // 提交审核（REQ-004）：草稿态才能送审
  Result submitReview();
  bool enrollOpen(int64_t nowSeconds) const;
  bool canEnroll(int64_t nowSeconds) const;

  int64_t activityId;
  int64_t organizerId;
  std::string title;
  std::string category;      // 类别，如 讲座 / 演出 / 志愿服务
  std::string club;          // 主办社团
  std::string campus;        // 校区
  std::string intro;
  ActivityStatus status;
  int64_t enrollStartTime;
  int64_t enrollEndTime;
  int version;               // REQ-023 活动版本号
  bool replacementEnabled;   // REQ-009 是否开放候补
  // 场次同样由仓储按 activity_id 取，外键落法见 2.2 节
};

// 报名记录：一条记录同时承载普通报名、候补与递补（REQ-024），
// 实验二 7.2 节否掉了模型建议的独立 WaitlistRecord 实体。
struct Enrollment {
  Enrollment();

  bool occupiesQuota() const;      // 是否计入有效占用
  bool isClosed() const;           // 终止态：不再参与任何流转
  bool active() const;             // 已确认 / 已签到
  // 类图 Enrollment.requestCancel()：只判定本人能否发起取消，
  // 名额释放与递补触发在 CapacityService 里做（REQ-008、REQ-021
  // ）。
  Result requestCancel(int64_t nowSeconds, int64_t enrollEndTime) const;

  std::string enrollNo;            // PK
  int64_t activityId;
  int64_t sessionId;
  int64_t ticketTypeId;
  int64_t participantId;
  std::string participantName;
  std::string participantPhone;    // 明文存、出口脱敏（REQ-029）
  EnrollmentStatus status;
  int quantity;                    //
      // 一次报名张数，限购按张计（REQ-007）
  int64_t paidAmount;            // 提交时单价快照 × 张数
  std::string requestToken;        // UK，幂等标识（REQ-020）
  int pageVersion;                 // 提交时的页面版本（REQ-023）
  int64_t submitTime;
  int64_t cancelTime;
  int64_t checkinTime;           // 0 表示未签到
  int64_t checkinOperatorId;     // 经办人（REQ-011）
  int64_t notifyTime;            // 递补通知发出时间（REQ-021）
  int overdueTimes;                // 连续逾期次数（REQ-021）
  std::string entryCode;           // 入场码 = 编号 + 校验位
  std::string cancelReason;        // 取消原因，界面5
      // 的二次确认要填
};

// 候补队列（票种上的行为入口，REQ-009、021）
class WaitlistQueue {
 public:
  WaitlistQueue();   // closed_ 必须显式初始化，否则读到栈上的残留值
  // 入队并返回位次（从 1 开始，按受理时间排序）
  int enqueue(Enrollment* e);
  // 队首候补记录编号，空队列返回空串
  std::string head() const;
  void remove(const std::string& enrollNo);
  // 某人是否还有资格继续排队（连续两次逾期后本轮不再递
  // 补）
  bool Blocked(int64_t participantId) const;
  void Block(int64_t participantId);
  void ResetBlock(int64_t participantId);
  void close();
  bool closed() const { return closed_; }
  size_t size() const { return order_.size(); }
  const std::vector<std::string>& order() const { return order_; }
  int PositionOf(const std::string& enrollNo) const;
  // 读回落盘数据时按原顺序重建队列，不改变既有位次（REQ-009）
  void orderForLoad(const std::string& enrollNo) { order_.push_back(enrollNo); }

 private:
  bool closed_;
  std::vector<std::string> order_;          // 按受理顺序的报名编号
  std::vector<int64_t> blockedParticipants_;
};

// 名额规则（REQ-022、REQ-027）
class CapacityRule {
 public:
  // 守恒式：总名额 = 剩余 + 已确认 + 待支付 + 递补待确认
  static bool invariantHolds(int totalCount, int remainingCount,
                             int confirmedCount, int pendingPayCount,
                             int replacementPendingCount);
  // 守恒式残差，用于界面9 的对账明细与报告里的差异说明
  static int Residual(int totalCount, int remainingCount, int confirmedCount,
                      int pendingPayCount, int replacementPendingCount);
  // 名额下限 = 有效占用（REQ-022）
  static bool checkLowerBound(int totalQuota, int effectiveOccupancy);
  static std::string DescribeBound(int remainingCount, int confirmedCount,
                                   int pendingPayCount,
                                   int replacementPendingCount);
};

// 状态机（REQ-024）：状态只能由它决定，服务层不得直接改status 字段。
class EnrollmentStateMachine {
 public:
  EnrollmentStateMachine();

  // 判定 from -> to 是否允许；actor 取"触发者"，与实验二表 6
  // 的
  // 触发者列一致（参与者 / 组织者 / 检票人员 / 管理员 / 定
  // 时任务 / 系统）。
  Result Check(EnrollmentStatus from, EnrollmentStatus to,
               const std::string& actor) const;
  // 直接执行转换（内部先判定），并按目标状态回填时间与
  // 经办人。
  Result Apply(Enrollment* e, EnrollmentStatus to, const std::string& actor,
               int64_t operatorId, int64_t nowSeconds) const;
  // 某状态下允许的去向，界面与自检都用得到。
  std::vector<EnrollmentStatus> AllowedTargets(EnrollmentStatus from) const;
  bool IsForbidden(EnrollmentStatus from, EnrollmentStatus to) const;

 private:
  std::map<int, std::vector<EnrollmentStatus> > allowed_;
};

// 撤销签到申请与审批（REQ-011：检票人员只能申请，管理员
// 执行）
struct RevokeRequest {
  RevokeRequest();
  int64_t id;
  std::string enrollNo;
  int64_t activityId;
  int64_t applicantId;      // 检票人员
  int64_t adminId;          // 审批并执行的管理员
  std::string reason;
  ReviewResult result;
  bool executed;
  int64_t applyTime;
  int64_t handleTime;
};

// 延长报名申请（REQ-010）
struct ExtensionRequest {
  ExtensionRequest();
  int64_t id;
  int64_t activityId;
  int64_t applicantId;
  int64_t newDeadline;
  std::string reason;
  ReviewResult result;
  int64_t applyTime;
  int64_t handleTime;
};

// 关键信息变更（REQ-026）：前后值对照，审核期间详情页仍
// 展示原信息
struct KeyInfoChange {
  KeyInfoChange();
  int64_t id;
  int64_t activityId;
  std::string field;         // 变更字段名
  std::string oldValue;
  std::string newValue;
  bool critical;             //
      // 是否关键项（时间、地点、票种规则）
  ReviewResult result;
  std::string reason;        // 审批意见（驳回必填）
  int64_t submitTime;
  int64_t handleTime;
};

// 资质审核记录（REQ-025）
struct QualificationReview {
  QualificationReview();
  int64_t id;
  int64_t organizerId;
  std::string materials;     // 材料摘要
  ReviewResult result;
  std::string reason;
  int64_t submitTime;
  int64_t handleTime;
};

// 应退名单（REQ-008、012、031）
struct RefundRecord {
  RefundRecord();
  int64_t id;
  std::string enrollNo;
  int64_t activityId;
  int64_t amount;          // 应退金额（分）
  bool marked;               // 组织者已线下退款并标记
  int64_t createTime;
  int64_t markTime;
};

// 名单快照元数据（REQ-013、029）
struct ExportSnapshot {
  ExportSnapshot();
  std::string snapshotId;
  int64_t activityId;
  int64_t requesterId;
  int64_t dataTimePoint;   // 数据时点，统计与名单同源
  int64_t downloadExpireTime;
  int rowCount;
  std::string filterDesc;
  std::string filePath;
};

// 站内通知（REQ-035 站内部分）
struct Notice {
  Notice();
  int64_t noticeId;
  int64_t userId;
  NoticeType type;
  std::string title;
  std::string body;
  int64_t createTime;
  bool read;
};

// 关键操作日志（REQ-015、028）：只追加，不提供修改与删除
// 接口
struct LogEntry {
  LogEntry();
  LogEntry(LogType type, int64_t operatorId, const std::string& objectId,
           const std::string& result, const std::string& detail);
  int64_t logId;
  LogType type;
  int64_t operatorId;
  std::string objectId;
  std::string result;        // 成功 / 拒绝（含原因）
  std::string detail;
  int64_t happenTime;
};

#endif  // SRC_DOMAIN_DOMAIN_H_
