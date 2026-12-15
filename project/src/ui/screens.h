// 控制台程序的界面层：实验二第 5 章的九个界面在这里逐
// 个落地。
// 界面只做输入输出与格式，业务判断一律调服务层（包图①→②→③的单向依赖）。
#ifndef SRC_UI_SCREENS_H_
#define SRC_UI_SCREENS_H_

#include <cstdint>
#include <string>

#include "api/facade.h"

class ConsoleApp {
 public:
  ConsoleApp();

  // 主循环：按角色给出功能菜单，返回进程退出码
  int Run();
  void Banner();

  // 九个界面（与实验二第 5 章的界面编号一一对应）
  void ScreenLogin();        // 界面1 登录与注册（M1）
  void ScreenOrganizer();    // 界面2
      // 活动创建与管理，含检票授权（M2）
  void ScreenBrowse();       // 界面3 活动列表与筛选（M3）
  void ScreenEnroll();       // 界面4 报名表单与确认页（M4）
  void ScreenMine();         // 界面5 我的报名与递补确认（M5＋M9）
  void ScreenRoster();       // 界面7 名单、统计与导出（M7）
  void ScreenReviewDesk();   // 界面8 审核工作台（M8＋M10）
  void ScreenCheckinDesk();  // 界面6 签到核验台（M6）
  void ScreenOps();          // 界面9
      // 运维：定时任务、对账、日志（M11＋M5）

 private:
  void EnrollFlowFor(int64_t activityId);
  void DraftFlow();
  void QuotaFlow();
  void CancelActivityFlow();
  void QualificationFlow();
  void ExtensionFlow();
  void KeyChangeFlow();
  void RevokeFlow();
  void RosterFilterFlow();
  void LogQueryFlow();
  std::string MenuForRole();

  Facade& fa_;
};

#endif  // SRC_UI_SCREENS_H_
