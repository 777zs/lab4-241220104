// 业务服务层的实现类声明与组装根（对应实验二组件图里
// 的九个业务组件）。
// 界面层只通过 AppContext 拿到接口，不直接 new 实现类，
// 这样"谁调谁"在代码里和组件图对得上。
#ifndef SRC_SERVICES_APP_H_
#define SRC_SERVICES_APP_H_

#include <cstdint>
#include <string>
#include <vector>

#include "common/clock.h"
#include "domain/domain.h"
#include "infra/store.h"
#include "services/interfaces.h"

// 日志服务：只追加，没有对外暴露修改与删除（REQ-015、REQ-028）
class AuditLogService : public IAuditLogService {
 public:
  explicit AuditLogService(Repository* repo) : repo_(repo) {}
  virtual Result append(const LogEntry& entry);
  virtual std::vector<LogEntry> query(const std::string& type,
                                      const std::string& operatorName,
                                      int64_t activityId, int64_t from,
                                      int64_t to);
  bool lastWriteFailed() const { return lastWriteFailed_; }

 private:
  Repository* repo_;
  bool lastWriteFailed_ = false;
};

// 通知服务：站内通知落库，外部渠道只留接口位（REQ-035）
class NotificationService {
 public:
  explicit NotificationService(Repository* repo) : repo_(repo) {}
  void notifyPromotion(const Enrollment& e);
  void notifyChange(const Activity& a, const std::string& summary);
  void notifyActivityCanceled(const Activity& a, const std::string& reason);
  void notifyReviewResult(int64_t userId, const std::string& what,
                          bool pass, const std::string& reason);
  void notifyDeadlineExtended(const Activity& a, int64_t newDeadline);
  // 外部渠道预留：本期只打日志，不真实发送（待甲方确认
  // 阈值，REQ-034/035）
  void sendExternal(const std::string& channel, const std::string& target,
                    const std::string& body);
  std::vector<std::string> externalQueue() const { return externalQueue_; }

 private:
  int64_t Add(int64_t userId, NoticeType type, const std::string& title,
                const std::string& body);
  Repository* repo_;
  std::vector<std::string> externalQueue_;
};

// 名额与候补服务：改 remainingCount 的唯一入口（REQ-019、REQ-027）
class CapacityService : public ICapacityService {
 public:
  CapacityService(Repository* repo, AuditLogService* audit,
                  NotificationService* notify)
      : repo_(repo), audit_(audit), notify_(notify) {}

  // 调用方须已持有该票种的行锁并在事务内
  virtual bool deductInTransaction(int64_t ticketTypeId, int qty);
  virtual void releaseAndPromote(int64_t ticketTypeId);
  virtual ConsistencyReport reconcile(int64_t activityId);

  // 候补入队，返回位次（REQ-009）
  int enrollWaitlist(Enrollment* e);
  // 名额释放后按队列顺序尝试递补（REQ-021）
  int tryPromote(int64_t ticketTypeId, int maxCount);

 private:
  Repository* repo_;
  AuditLogService* audit_;
  NotificationService* notify_;
};

// 报名处理：表单令牌、幂等、版本校验、记录生成与取消
// （M4）
class EnrollmentService : public IEnrollmentService {
 public:
  EnrollmentService(Repository* repo, CapacityService* capacity,
                    AuditLogService* audit, NotificationService* notify);

  virtual FormToken openForm(int64_t sessionId, int64_t ticketTypeId,
                             int64_t participantId);
  virtual EnrollResult submit(const EnrollCommand& cmd);
  virtual EnrollResult cancel(const std::string& enrollNo, int64_t operatorId,
                              const std::string& reason);
  virtual EnrollResult joinWaitlist(int64_t ticketTypeId,
                                    int64_t participantId,
                                    const std::string& requestToken);
  virtual EnrollResult confirmReplacement(const std::string& enrollNo,
                                          int64_t participantId,
                                          bool accept);

  // 界面5 需要看到的列表与位次
  std::vector<Enrollment*> MyEnrollments(int64_t participantId);

 private:
  Result validateFields(const EnrollCommand& cmd) const;
  Result checkDeadlineAndSale(const Activity* a, const TicketType* t) const;

  Repository* repo_;
  CapacityService* capacity_;
  AuditLogService* audit_;
  NotificationService* notify_;
  EnrollmentStateMachine machine_;
};

// 签到核验：核验、重复判定、撤销申请与审批执行（M6）
class CheckinService : public ICheckinService {
 public:
  CheckinService(Repository* repo, AuditLogService* audit);
  virtual VerifyResult verify(const std::string& input, int64_t checkerId);
  virtual Result applyRevoke(const std::string& enrollNo,
                             const std::string& reason, int64_t applicantId);
  virtual Result executeRevoke(int64_t requestId, int64_t adminId);
  // 签到数与签到率（界面8 底部统计）
  void CheckinStats(int64_t activityId, int* total, int* checked);

 private:
  bool Authorized(int64_t checkerId, int64_t activityId) const;
  std::vector<Enrollment*> MatchByNameSuffix(const std::string& suffix) const;

  Repository* repo_;
  AuditLogService* audit_;
  EnrollmentStateMachine machine_;
};

// 活动管理：草稿、送审、名额调整、停售、活动取消（M2）
class ActivityManageService : public IActivityManageService {
 public:
  ActivityManageService(Repository* repo, AuditLogService* audit,
                        NotificationService* notify);
  virtual Result saveDraft(Activity* a);
  virtual Result submitForReview(int64_t activityId);
  virtual Result review(int64_t activityId, bool pass,
                        const std::string& reason, int64_t adminId);
  virtual AdjustResult adjustQuota(int64_t ticketTypeId, int newTotal);
  virtual Result stopSale(int64_t ticketTypeId);
  virtual Result cancelActivity(int64_t activityId, const std::string& reason,
                                int64_t operatorId);
  // 界面6 的检票授权表：按活动授权、可撤销（REQ-025）
  Result grantChecker(int64_t organizerId, int64_t checkerId,
                      int64_t activityId, bool revoke);

 private:
  Repository* repo_;
  AuditLogService* audit_;
  NotificationService* notify_;
  EnrollmentStateMachine machine_;
};

// 审核工作流：资质、延长报名、关键信息变更（M8）
class ReviewService {
 public:
  ReviewService(Repository* repo, AuditLogService* audit,
                NotificationService* notify);
  Result submitQualification(int64_t organizerId, const std::string& materials);
  Result reviewQualification(int64_t reviewId, bool pass,
                             const std::string& reason, int64_t adminId);
  Result applyExtension(int64_t activityId, int64_t applicantId,
                        int64_t newDeadline, const std::string& reason);
  Result reviewExtension(int64_t requestId, bool pass,
                         const std::string& reason, int64_t adminId);
  Result submitKeyChange(int64_t activityId, const std::string& field,
                         const std::string& oldValue, const std::string&
                             newValue,
                         bool critical, int64_t applicantId);
  Result reviewKeyChange(int64_t changeId, bool pass,
                         const std::string& reason, int64_t adminId);

 private:
  Repository* repo_;
  AuditLogService* audit_;
  NotificationService* notify_;
};

// 名单与统计：快照导出、下载时效、容量统计（M7）
class ExportService : public IExportService {
 public:
  ExportService(Repository* repo, AuditLogService* audit);
  virtual Result exportRoster(const RosterFilter& filter, int64_t requesterId,
                              ExportSnapshot* out);
  virtual Result download(const std::string& snapshotId, int64_t requesterId,
                          std::string* path);
  // 界面9 的统计块：八个数字 + 守恒等式
  struct Stats {
    Stats()
        : activityId(0), total(0), remaining(0), confirmed(0), pendingPay(0),
          replacementPending(0), waitlisted(0), checkedIn(0), absent(0),
          canceled(0), refunded(0), residual(0) {}
    int64_t activityId;
    int total;
    int remaining;
    int confirmed;
    int pendingPay;
    int replacementPending;
    int waitlisted;
    int checkedIn;
    int absent;
    int canceled;
    int refunded;
    int residual;
    std::string equation;
  };
  bool StatsOf(int64_t activityId, std::vector<Stats>* out);
  // 应退名单（REQ-012、031）
  int BuildRefundList(int64_t activityId, const std::string& reason);

 private:
  Repository* repo_;
  AuditLogService* audit_;
};

// 定时任务（M11）：截止控制、递补计时、缺席标记与名单
// 关闭
class WaitlistPromotionJob {
 public:
  WaitlistPromotionJob(Repository* repo, CapacityService* capacity,
                       NotificationService* notify, AuditLogService* audit);

  // 名额释放触发（时序图③之后的自动递补）
  int onQuotaReleased(int64_t ticketTypeId);
  // 报名截止触发：队列关闭 + 候补记录转"候补已结束"
  int onDeadlinePassed(int64_t activityId);
  // 每轮扫描：30 分钟逾期未确认的顺延，两次逾期者本轮不
  // 再递补
  int sweepReplacementTimeout();
  // 签到窗口关闭后标记缺席（REQ-030）
  int markAbsent();
  // 全量对账（REQ-027、032）
  ConsistencyReport reconcileAll();
  // 供演示：把所有活动的截止状态推进一遍
  void tick();

 private:
  Repository* repo_;
  CapacityService* capacity_;
  NotificationService* notify_;
  AuditLogService* audit_;
  EnrollmentStateMachine machine_;
};

// 组装根：一个进程里只有一套服务实例，界面与测试都从
// 这里取
class AppContext {
 public:
  static AppContext& Instance();

  Repository* repo() { return &repo_; }
  ServerClock* clock() { return &clock_; }
  IEnrollmentService* enrollment() { return &enrollment_; }
  ICapacityService* capacity() { return &capacity_; }
  ICheckinService* checkin() { return &checkin_; }
  IActivityManageService* activity() { return &activity_; }
  IExportService* exportService() { return &exporter_; }
  IAuditLogService* audit() { return &audit_; }
  NotificationService* notify() { return &notify_; }
  ReviewService* review() { return &review_; }
  WaitlistPromotionJob* job() { return &job_; }
  ExportService* exportImpl() { return &exporter_; }

  // 演示与测试用：重建一套服务（换数据目录后调用）
  void Rebuild();

 private:
  AppContext();
  Repository& repo_;
  ServerClock& clock_;
  AuditLogService audit_;
  NotificationService notify_;
  CapacityService capacity_;
  EnrollmentService enrollment_;
  CheckinService checkin_;
  ActivityManageService activity_;
  ReviewService review_;
  ExportService exporter_;
  WaitlistPromotionJob job_;
};

#endif  // SRC_SERVICES_APP_H_
