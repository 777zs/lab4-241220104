// 服务层接口（照实验二服务类图 UML服务类图.png 逐个落地
// ）。
// 六个接口是界面能触达的全部入口，方法名与设计图一致
// ，
// 越权判断可以按接口方法配置，不必读实现代码（见实验
// 二 3.2 节）。
#ifndef SRC_SERVICES_INTERFACES_H_
#define SRC_SERVICES_INTERFACES_H_

#include <cstdint>
#include <string>
#include <vector>

#include "common/common.h"
#include "domain/domain.h"

// 报名表单令牌：进确认页时下发，带一次性标识与页面版
// 本（REQ-020、023）
struct FormToken {
  FormToken() : pageVersion(0), ticketTypeId(0), sessionId(0), issuedAt(0) {}
  std::string requestToken;
  int pageVersion;
  int64_t ticketTypeId;
  int64_t sessionId;
  int64_t issuedAt;
  bool valid = false;
};

// 提交报名的命令对象（包图⑥公共契约里的 DTO）
struct EnrollCommand {
  EnrollCommand()
      : participantId(0),
        sessionId(0),
        ticketTypeId(0),
        quantity(1),
        pageVersion(0),
        joinWaitlistIfFull(false) {}
  int64_t participantId;
  int64_t sessionId;
  int64_t ticketTypeId;
  int quantity;
  std::string name;
  std::string phone;
  std::string requestToken;
  int pageVersion;
  bool joinWaitlistIfFull;
};

// 报名类调用的返回：成功带编号与状态，失败带原因与下
// 一步
struct EnrollResult {
  EnrollResult() : status(ENR_CONFIRMED), position(0), amount(0) {}
  Result base;
  std::string enrollNo;
  EnrollmentStatus status;
  int position;          // 候补位次（REQ-009）
  int64_t amount;      // 单价快照 × 张数（REQ-007）
};

// 名额调整结果：被拒时给出当前有效占用与可行下限（REQ-022）
struct AdjustResult {
  AdjustResult() : lowerBound(0) {}
  Result base;
  int lowerBound;
};

// 核验结果：命中多条时列候选，不自动取第一条（界面8）
struct VerifyResult {
  VerifyResult() : alreadyCheckedIn(false), status(ENR_CONFIRMED) {}
  Result base;
  std::string enrollNo;
  std::string name;
  std::string phoneMasked;
  std::string ticketName;
  std::string statusText;
  std::vector<std::string> candidates;
  bool alreadyCheckedIn;
  EnrollmentStatus status;
};

// 名单筛选条件（界面9 的四级筛选）
struct RosterFilter {
  RosterFilter() : activityId(0), sessionId(0), ticketTypeId(0) {}
  int64_t activityId;
  int64_t sessionId;
  int64_t ticketTypeId;
  std::string statusNames;   // "全部" 或逗号分隔的中文状态
  std::string Describe() const;
};

// 守恒对账报告（REQ-027、REQ-032）
struct ConsistencyReport {
  ConsistencyReport() : checked(0), passed(0), failed(0) {}
  int checked;
  int passed;
  int failed;
  std::vector<std::string> details;
  std::string Summary() const;
};

class IEnrollmentService {
 public:
  virtual ~IEnrollmentService() {}
  virtual FormToken openForm(int64_t sessionId, int64_t ticketTypeId,
                             int64_t participantId) = 0;
  virtual EnrollResult submit(const EnrollCommand& cmd) = 0;
  virtual EnrollResult cancel(const std::string& enrollNo, int64_t operatorId,
                              const std::string& reason) = 0;
  virtual EnrollResult joinWaitlist(int64_t ticketTypeId,
                                    int64_t participantId,
                                    const std::string& requestToken) = 0;
  virtual EnrollResult confirmReplacement(const std::string& enrollNo,
                                          int64_t participantId,
                                          bool accept) = 0;
  // 界面5 的列表数据：只返回本人记录（REQ-006）
  virtual std::vector<Enrollment*> MyEnrollments(int64_t participantId) = 0;
};

class ICapacityService {
 public:
  virtual ~ICapacityService() {}
  virtual bool deductInTransaction(int64_t ticketTypeId, int qty) = 0;
  virtual void releaseAndPromote(int64_t ticketTypeId) = 0;
  virtual ConsistencyReport reconcile(int64_t activityId) = 0;
};

class ICheckinService {
 public:
  virtual ~ICheckinService() {}
  virtual VerifyResult verify(const std::string& input, int64_t checkerId) = 0;
  virtual Result applyRevoke(const std::string& enrollNo,
                             const std::string& reason,
                             int64_t applicantId) = 0;
  virtual Result executeRevoke(int64_t requestId, int64_t adminId) = 0;
};

class IActivityManageService {
 public:
  virtual ~IActivityManageService() {}
  virtual Result saveDraft(Activity* a) = 0;
  virtual Result submitForReview(int64_t activityId) = 0;
  virtual Result review(int64_t activityId, bool pass,
                        const std::string& reason, int64_t adminId) = 0;
  virtual AdjustResult adjustQuota(int64_t ticketTypeId, int newTotal) = 0;
  virtual Result stopSale(int64_t ticketTypeId) = 0;
  virtual Result cancelActivity(int64_t activityId, const std::string& reason,
                                int64_t operatorId) = 0;
};

class IExportService {
 public:
  virtual ~IExportService() {}
  virtual Result exportRoster(const RosterFilter& filter, int64_t requesterId,
                              ExportSnapshot* out) = 0;
  virtual Result download(const std::string& snapshotId,
                          int64_t requesterId, std::string* path) = 0;
};

class IAuditLogService {
 public:
  virtual ~IAuditLogService() {}
  virtual Result append(const LogEntry& entry) = 0;
  virtual std::vector<LogEntry> query(const std::string& type,
                                      const std::string& operatorName,
                                      int64_t activityId, int64_t from,
                                      int64_t to) = 0;
};

#endif  // SRC_SERVICES_INTERFACES_H_
