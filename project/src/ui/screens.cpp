// 参与者侧界面：登录注册、活动列表、报名表单与确认页
// 、我的报名。
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "ui/console.h"
#include "ui/screens.h"

namespace {

}  // namespace

ConsoleApp::ConsoleApp() : fa_(Facade::Instance()) {}

void ConsoleApp::Banner() {
  ui::InitConsole();
  ui::Title("活动票务与报名系统（实验三原型）");
  ui::Show("依据实验二的用例图、类图、"
      "时序图与状态图实现，控制台版本");
  ui::Blank();
}

void ConsoleApp::ScreenLogin() {
  std::vector<std::string> items;
  items.push_back("登录");
  items.push_back("注册新账号");
  items.push_back("查看当前登录身份");
  items.push_back("退出登录");
  while (true) {
    int c = ui::Choose("界面1  登录与注册" +
                           (fa_.signedIn() ? "（"
                               "已登录：" + fa_.WhoText() + "）"
                                           : ""),
                       items);
    if (c == 0) return;
    if (c == 1) {
      std::string phone = ui::ReadLine("手机号：");
      std::string pwd = ui::ReadLine("密码：");
      ui::ShowResult(fa_.Login(phone, pwd));
    } else if (c == 2) {
      std::string phone = ui::ReadLine("手机号（11 位，用于登录）"
          "：");
      std::string name = ui::ReadLine("姓名：");
      std::string pwd = ui::ReadLine("密码（至少 6 位）：");
      int role = ui::ReadInt("角色：1 参与者  2 组织者  3 "
          "检票人员  4 管理员",
                             1, 4);
      ui::ShowResult(fa_.Register(phone, name, pwd,
                                  static_cast<Role>(role - 1)));
    } else if (c == 3) {
      if (!fa_.signedIn()) {
        ui::Show("当前未登录");
      } else {
        ui::ShowKeyValue("账号", fa_.session().name);
        ui::ShowKeyValue("手机号", fa_.session().phone);
        ui::ShowKeyValue("角色", fa_.RoleText());
        ui::ShowKeyValue("登录时"
            "刻", ServerClock::Format(fa_.session().loginTime));
      }
    } else if (c == 4) {
      ui::ShowResult(fa_.Logout());
      return;
    }
    ui::Blank();
  }
}

void ConsoleApp::ScreenBrowse() {
  while (true) {
    std::vector<Activity*> all = fa_.repo()->Activities();
    std::vector<std::string> items;
    items.push_back("按关键字/类别搜索");
    items.push_back("按校区筛选");
    items.push_back("按状态筛选");
    items.push_back("查看全部可报名活动");
    items.push_back("进入某个活动的报名表单");
    int c = ui::Choose("界面3  活动列表（"
        "当前 " + str::Num(all.size()) +
                           " 个活动）",
                       items);
    if (c == 0) return;
    std::string kw, campus, status;
    if (c == 1) kw = ui::ReadLine("关键字（名称/类别/主办）：");
    if (c == 2) {
      campus = ui::ReadLine("校区（全部/东校区/南校区/北校区）"
          "：");
      if (campus.empty()) campus = "全部";
    }
    if (c == 3) status = ui::ReadLine("状态（全部/报名中/已发布/"
        "已截止）：");
    std::vector<ActivityCard> cards =
        fa_.BrowseActivities(kw, campus, c == 4 ? "报名中,已发"
            "布" : status);
    if (cards.empty()) {
      ui::Show("没有符合条件的活动；"
          "已截止与草稿不出现在公开列表（REQ-010）");
      ui::Blank();
      continue;
    }
    std::vector<std::vector<std::string> > rows;
    for (size_t i = 0; i < cards.size(); ++i) {
      std::vector<std::string> r;
      r.push_back(str::Num(cards[i].activityId));
      r.push_back(cards[i].title);
      r.push_back(cards[i].campus);
      r.push_back(cards[i].statusText);
      r.push_back(str::Num(cards[i].sessions) + " 场");
      r.push_back(cards[i].deadlineText);
      rows.push_back(r);
    }
    ui::ShowTable(std::vector<std::string>{"编"
        "号", "活动", "校区", "状态",
                                           "场次", "截止"},
                  rows);
    ui::Blank();
    ui::ShowLines(cards[0].ticketLines);
    if (c == 5 || ui::ReadYesNo("是否进入其中某个活动的报名表"
        "单")) {
      int64_t id = fa_.signedIn()
                         ? ui::ReadLong("活动编号：", 1, 999999)
                         : ui::ReadLong("活动编号（须先登录，"
                             "此处仅作演示）：", 1,
                                        999999);
      EnrollFlowFor(id);
    }
    ui::Blank();
  }
}

void ConsoleApp::EnrollFlowFor(int64_t activityId) {
  // 三步固定流程（REQ-033）：选场次票种 → 填写确认 → 提
  // 交并回显结果
  Activity* a = fa_.repo()->FindActivity(activityId);
  if (a == NULL) {
    ui::ShowResult(RejectCatalog::Of(REJECT_PARAM_INVALID, "无此活动"));
    return;
  }
  ui::Title("界面4  " + a->title + " 报名");
  ui::Show("报名时间：" + std::string(a->enrollStartTime != 0
                                          ? ServerClock::Format(
                                                a->enrollStartTime)
                                          : "") +
           " ~ " + ServerClock::Format(a->enrollEndTime));
  ui::Show("当前距截止：" + fa_.DeadlineCountdown(activityId) +
           "（服务器时间 " +
               ServerClock::Format(ServerClock::Instance().Now()) +
           "）");
  std::vector<ActivitySession> sessions = fa_.repo()->SessionsOf(activityId);
  if (sessions.empty()) {
    ui::Show("该活动尚未排期场次");
    return;
  }
  for (size_t i = 0; i < sessions.size(); ++i) {
    std::ostringstream os;
    os << "场次" << sessions[i].seqNo << "  "
       << ServerClock::Format(sessions[i].beginTime) << "  "
       << sessions[i].venue;
    ui::Show(os.str());
    std::vector<TicketType> tickets =
        fa_.repo()->TicketTypesOfSession(sessions[i].sessionId);
    for (size_t j = 0; j < tickets.size(); ++j) {
      ui::Show("    " + str::Num(tickets[j].ticketTypeId) + ". " +
               fa_.DescribeTicket(tickets[j]));
    }
  }
  int64_t tid = ui::ReadLong("选择票种编号（0 返回）：", 0, 999999);
  if (tid == 0) return;
  TicketType* t = fa_.repo()->FindTicketType(tid);
  if (t == NULL) {
    ui::Show("票种不存在");
    return;
  }
  FormToken f = fa_.enrollment()->openForm(t->sessionId, tid,
                                           fa_.session().accountId);
  EnrollCommand cmd;
  cmd.participantId = fa_.session().accountId;
  cmd.sessionId = t->sessionId;
  cmd.ticketTypeId = tid;
  cmd.requestToken = f.requestToken;
  cmd.pageVersion = f.pageVersion;
  ui::Show("已下发一次性请求标识 " + f.requestToken +
           "（刷新页面会换标识，旧标识的重复提交不会新增记录）");
  cmd.name = fa_.signedIn() ? fa_.session().name
                                      : ui::ReadLine("姓名：");
  cmd.phone = fa_.signedIn() ? fa_.session().phone
                                       : ui::ReadLine("手机号：");
  cmd.quantity = ui::ReadInt("张数：", 1, limits::kPerUserLimitMax);
  cmd.joinWaitlistIfFull = ui::ReadYesNo("名额已满时是否加入候补");

  ui::Rule();
  ui::Show("确认页信息（提交前请核对）");
  ui::ShowKeyValue("活动", a->title);
  ActivitySession* se = fa_.repo()->FindSession(t->sessionId);
  ui::ShowKeyValue("场次", ServerClock::Format(se->beginTime));
  ui::ShowKeyValue("票种", t->name);
  ui::ShowKeyValue("单价", t->freeTicket ? "免费" : str::Yuan(t->price));
  ui::ShowKeyValue("张数", str::Num(cmd.quantity));
  ui::ShowKeyValue("应付", str::Yuan(t->price * cmd.quantity));
  ui::ShowKeyValue("姓名", cmd.name);
  ui::ShowKeyValue("手机号", str::MaskPhone(cmd.phone));
  ui::ShowKeyValue("页面版本", str::Num(cmd.pageVersion));
  if (!ui::ReadYesNo("确认提交")) return;

  EnrollResult r = fa_.enrollment()->submit(cmd);
  ui::ShowResult(r.base);
  if (!r.enrollNo.empty()) {
    ui::ShowKeyValue("报名编号", r.enrollNo);
    ui::ShowKeyValue("入场码", str::MakeEntryCode(r.enrollNo));
    ui::ShowKeyValue("状态", EnrollmentStatusName(r.status));
    if (r.position > 0) ui::ShowKeyValue("候补位次", str::Num(r.position));
    if (r.amount > 0) ui::ShowKeyValue("金额", str::Yuan(r.amount));
  }
  ui::Pause();
}

void ConsoleApp::ScreenEnroll() {
  while (true) {
    if (!fa_.signedIn()) {
      ui::Show("请先在界面1 登录（REQ-006：报名须实名登录）");
      ScreenLogin();
      continue;
    }
    int c = ui::Choose("界面4  报名入口",
                       std::vector<std::string>{"去界面3 挑选活动",
                                                "输入活动编号直接报名"});
    if (c == 0) return;
    if (c == 1) {
      ScreenBrowse();
      return;
    }
    int64_t id = ui::ReadLong("活动编号：", 1, 999999);
    EnrollFlowFor(id);
  }
}

void ConsoleApp::ScreenMine() {
  while (true) {
    if (!fa_.signedIn()) {
      ui::Show("请先登录");
      return;
    }
    std::vector<Enrollment*> rows =
        fa_.enrollment()->MyEnrollments(fa_.session().accountId);
    std::vector<std::vector<std::string> > table;
    for (size_t i = 0; i < rows.size(); ++i) {
      EnrollmentRow r = fa_.RowOf(*rows[i], VIEW_SELF);
      std::vector<std::string> line;
      line.push_back(r.enrollNo);
      line.push_back(r.activityTitle);
      line.push_back(r.ticketName);
      line.push_back(r.statusText);
      line.push_back(r.phoneDisplay);
      line.push_back(r.extra);
      table.push_back(line);
    }
    ui::Rule();
    ui::ShowTable(std::vector<std::string>{"编"
        "号", "活动", "票种", "状态",
                                           "手机号", "备注"},
                  table);
    int unread = fa_.UnreadNotices();
    int c = ui::Choose("界面5  我的报名（"
        "未读通知 " + str::Num(unread) + " 条）",
                       std::vector<std::string>{"取消报名", "确认递补",
                                                "放弃递补", "查看通知",
                                                "查看本人报名记录详情"});
    if (c == 0) return;
    if (c == 5) {
      std::string no = ui::ReadLine("报名编号：");
      Enrollment* e = fa_.repo()->FindEnrollment(no);
      if (e == NULL) {
        ui::Show("没有该编号的记录");
        continue;
      }
      EnrollmentRow r = fa_.RowOf(*e, VIEW_SELF);
      ui::ShowKeyValue("活动", r.activityTitle);
      ui::ShowKeyValue("票种", r.ticketName);
      ui::ShowKeyValue("状态", r.statusText);
      ui::ShowKeyValue("手机号", r.phoneDisplay);
      ui::ShowKeyValue("金额", r.amountText);
      ui::ShowKeyValue("入场码", str::MakeEntryCode(e->enrollNo));
      ui::ShowKeyValue("提交时刻", ServerClock::Format(e->submitTime));
      continue;
    }
    if (c == 4) {
      std::vector<Notice*> ns = fa_.Notices(false);
      if (ns.empty()) ui::Show("暂无通知");
      for (size_t i = 0; i < ns.size(); ++i) {
        std::ostringstream os;
        os << (ns[i]->read ? " "
            " " : "* ") << ServerClock::Format(ns[i]->createTime)
           << "  [" << NoticeTypeName(ns[i]->type) << "] " << ns[i]->title
           << "  " << ns[i]->body;
        ui::Show(os.str());
      }
      if (ui::ReadYesNo("全部标记为已读")) {
        for (size_t i = 0; i < ns.size(); ++i) fa_.ReadNotice(ns[i]->noticeId);
      }
      ui::Pause();
      continue;
    }
    std::string no = ui::ReadLine("报名编号：");
    if (c == 1) {
      std::string reason = ui::ReadLine("取消原因：");
      ui::ShowResult(fa_.enrollment()->cancel(no, fa_.session().accountId,
                                              reason).base);
    } else {
      ui::ShowResult(fa_.enrollment()->confirmReplacement(
          no, fa_.session().accountId, c == 2).base);
    }
    ui::Pause();
  }
}
