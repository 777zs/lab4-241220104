// 接口层（实验二包图第②层）：登录态、DTO 组装与"界面能
// 拿到什么"的边界。
// 界面层不直接访问 Repository，一律经过这里，越权判断集中
// 在一个地方。
#ifndef SRC_API_FACADE_H_
#define SRC_API_FACADE_H_

#include <cstdint>
#include <string>
#include <vector>

#include "common/common.h"
#include "domain/domain.h"
#include "services/app.h"

// 手机号在三种场景下的显示口径（REQ-029）
enum PhoneView {
  VIEW_SELF = 0,     // 本人查看自己的记录：完整
  VIEW_ROSTER = 1,   // 组织者名单与导出：脱敏
  VIEW_CHECKIN = 2   // 检票端：一律脱敏
};

// 一次登录后的会话身份，界面顶部与日志的操作人都取这
// 里
struct SessionInfo {
  SessionInfo()
      : accountId(0), role(ROLE_PARTICIPANT), signedIn(false), loginTime(0) {}
  int64_t accountId;
  std::string name;
  std::string phone;
  Role role;
  bool signedIn;
  int64_t loginTime;
};

// 活动卡片：列表页与确认页共用（界面3、界面4）
struct ActivityCard {
  int64_t activityId;
  std::string title;
  std::string category;
  std::string club;
  std::string campus;
  std::string statusText;
  std::string enrollWindow;
  std::string deadlineText;
  int sessions;
  std::vector<std::string> ticketLines;
  int pageVersion;
};

// 报名行：界面5 与界面9 的列表项
struct EnrollmentRow {
  std::string enrollNo;
  std::string activityTitle;
  std::string ticketName;
  std::string statusText;
  std::string phoneDisplay;
  std::string name;
  std::string submitText;
  std::string amountText;
  std::string extra;   // 位次 / 倒计时 / 签到时刻
};

class Facade {
 public:
  static Facade& Instance();

  // ---------- M1 账号 ----------
  Result Register(const std::string& phone, const std::string& name,
                  const std::string& password, Role role);
  Result Login(const std::string& phone, const std::string& password);
  Result Logout();
  void UnlockAccount(const std::string& phone, int64_t operatorId);
  bool signedIn() const { return session_.signedIn; }
  const SessionInfo& session() const { return session_; }
  std::string RoleText() const;
  std::string WhoText() const;

  // ---------- 只读视图 ----------
  std::vector<ActivityCard> BrowseActivities(const std::string& keyword,
                                             const std::string& campus,
                                             const std::string& statusFilter);
  ActivityCard CardOf(int64_t activityId);
  std::string PhoneOf(const Enrollment& e, PhoneView view) const;
  EnrollmentRow RowOf(const Enrollment& e, PhoneView view);
  std::string DescribeTicket(const TicketType& t) const;
  std::string DeadlineCountdown(int64_t activityId);
  std::string ReplacementCountdown(const Enrollment& e);

  // ---------- 直通到各服务（界面调用点唯一） ----------
  IEnrollmentService* enrollment() { return app_.enrollment(); }
  ICapacityService* capacity() { return app_.capacity(); }
  ICheckinService* checkin() { return app_.checkin(); }
  IActivityManageService* activity() { return app_.activity(); }
  IExportService* exportService() { return app_.exportService(); }
  IAuditLogService* audit() { return app_.audit(); }
  NotificationService* notify() { return app_.notify(); }
  ReviewService* review() { return app_.review(); }
  WaitlistPromotionJob* job() { return app_.job(); }
  Repository* repo() { return app_.repo(); }
  AppContext* app() { return &app_; }
  void Rebuild() { app_.Rebuild(); }

  // 待办角标：界面主菜单显示，未读通知与待审批数量（REQ-021 的提醒口径）
  int UnreadNotices();
  std::vector<Notice*> Notices(bool unreadOnly);
  void ReadNotice(int64_t noticeId);

 private:
  Facade();
  AppContext& app_;
  SessionInfo session_;
};

#endif  // SRC_API_FACADE_H_
