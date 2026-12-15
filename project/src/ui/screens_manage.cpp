// 组织者、检票、名单、审核与运维五个界面的实现，以及
// 主循环。
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "ui/console.h"
#include "ui/screens.h"

namespace {

}  // namespace

int ConsoleApp::Run() {
  Banner();
  while (true) {
    if (!fa_.signedIn()) {
      ScreenLogin();
      if (!fa_.signedIn()) {
        int c = ui::Choose("尚未登录", std::vector<std::string>{
                                           "重新登录/注册", "退出程"
                                               "序"});
        if (c == 2 || c == 0) return 0;
        continue;
      }
    }
    std::vector<std::string> items;
    items.push_back("界面2  活动创建与管理（组织者）");
    items.push_back("界面3  活动列表与筛选");
    items.push_back("界面4  报名（表单与确认页）");
    items.push_back("界面5  我的报名与递补");
    items.push_back("界面6  签到核验台（检票人员）");
    items.push_back("界面7  名单、统计与导出（组织者）");
    items.push_back("界面8  审核工作台（管理员）");
    items.push_back("界面9  运维：定时任务、对账与日志（"
        "管理员）");
    items.push_back("切换账号（退出登录）");
    int c = ui::Choose("主菜单  当前身份：" + fa_.WhoText(), items);
    if (c == 0 || c == 9) {
      ui::ShowResult(fa_.Logout());
      if (c == 0) return 0;
      continue;
    }
    if (c == 1) ScreenOrganizer();
    else if (c == 2) ScreenBrowse();
    else if (c == 3) ScreenEnroll();
    else if (c == 4) ScreenMine();
    else if (c == 5) ScreenCheckinDesk();
    else if (c == 6) ScreenRoster();
    else if (c == 7) ScreenReviewDesk();
    else if (c == 8) ScreenOps();
  }
}

std::string ConsoleApp::MenuForRole() { return fa_.RoleText(); }

// ---------------- 界面2 组织者 ----------------

void ConsoleApp::DraftFlow() {
  ui::Title("新建活动草稿");
  Activity a;
  a.organizerId = fa_.session().accountId;
  a.title = ui::ReadLine("活动名称：");
  a.category = ui::Ask("类别（讲座/社团活动/体育/"
      "竞赛）", "讲座");
  a.club = ui::Ask("主办方", "计算机学院");
  a.campus = ui::Ask("校区（东校区/南校区/北校区）", "东校区");
  a.intro = ui::Ask("简介", "");
  a.enrollStartTime = ServerClock::Instance().Now();
  ui::Show("报名截止时间：可输入分钟数（如 1440 "
      "表示一天后），或 2026-12-01 18:00");
  a.enrollEndTime = ui::ReadDeadline("截止时间：");
  if (a.enrollEndTime == 0) return;
  a.replacementEnabled = ui::ReadYesNo("是否开放候补");

  Result r = fa_.activity()->saveDraft(&a);
  ui::ShowResult(r);
  if (!r.ok) return;
  int64_t activityId = 0;
  str::ParseLong(r.refId, &activityId);

  int sc = ui::ReadInt("添加几个场次：", 1, 5);
  for (int i = 1; i <= sc; ++i) {
    ActivitySession s;
    s.sessionId = fa_.repo()->NextId("activity_session");
    s.activityId = activityId;
    s.seqNo = i;
    s.venue = ui::Ask("场次" + str::Num(i) + " 地点", "主楼报告厅");
    s.beginTime = ui::ReadDeadline("开始时间（分钟数或时刻）：");
    s.endTime = s.beginTime + 2 * ServerClock::kHour;
    fa_.repo()->PutSession(s);
    int tc = ui::ReadInt("该场次添加几个票种：", 1, 4);
    for (int j = 1; j <= tc; ++j) {
      TicketType t;
      t.ticketTypeId = fa_.repo()->NextId("ticket_type");
      t.sessionId = s.sessionId;
      t.activityId = activityId;
      t.name = ui::Ask("票种" + str::Num(j) + " 名称", "普通票");
      t.totalCount = ui::ReadInt("名额总数：", limits::kMinQuota, 100000);
      double price = 0;
      t.freeTicket = ui::ReadYesNo("是否免费票");
      if (!t.freeTicket) {
        std::string p = ui::Ask("单价（元）", "0");
        str::ParseDouble(p, &price);
        t.price = static_cast<int64_t>(price * 100 + 0.5);
      }
      t.perUserLimit = ui::ReadInt("每人限购张数"
          "：", 1, limits::kPerUserLimitMax);
      fa_.repo()->PutTicketType(t);
    }
  }
  ui::Show("草稿与票档已录入，可在界面2 "
      "继续调整或直接送审");
  ui::Pause();
}

void ConsoleApp::QuotaFlow() {
  int64_t tid = ui::ReadLong("票种编号：", 1, 999999);
  TicketType* t = fa_.repo()->FindTicketType(tid);
  if (t == NULL) {
    ui::Show("票种不存在");
    return;
  }
  TicketCounters c = fa_.repo()->Counters(tid);
  ui::ShowKeyValue("票种", t->name);
  ui::ShowKeyValue("当前名额", str::Num(t->totalCount));
  ui::ShowKeyValue("剩余", str::Num(c.remaining));
  ui::ShowKeyValue("有效占用下限", str::Num(c.effectiveOccupancy()));
  ui::ShowKeyValue("说明", CapacityRule::DescribeBound(
                                c.remaining, c.confirmed, c.pendingPay,
                                c.replacementPending));
  int target = ui::ReadInt("调整为：", 1, 100000);
  AdjustResult r = fa_.activity()->adjustQuota(tid, target);
  ui::ShowResult(r.base);
  if (r.lowerBound > 0) {
    ui::ShowKeyValue("可行下限", str::Num(r.lowerBound));
  }
  ui::Pause();
}

void ConsoleApp::CancelActivityFlow() {
  int64_t id = ui::ReadLong("要取消的活动编号：", 1, 999999);
  std::string reason = ui::ReadLine("取消原因（必填）：");
  ui::ShowResult(fa_.activity()->cancelActivity(id, reason,
                                               fa_.session().accountId));
  ui::Pause();
}

void ConsoleApp::ScreenOrganizer() {
  Account* me = fa_.repo()->FindAccount(fa_.session().accountId);
  if (me == NULL || (me->role != ROLE_ORGANIZER && me->role != ROLE_ADMIN)) {
    ui::Show("本界面仅对组织者或管理员开放（REQ-002）");
    return;
  }
  std::vector<std::string> items;
  items.push_back("新建活动草稿（含场次与票档）");
  items.push_back("提交送审");
  items.push_back("调整名额（含下限校验）");
  items.push_back("票种停售/恢复");
  items.push_back("取消活动（生成应退名单）");
  items.push_back("授权/撤销检票人员");
  items.push_back("我的资质状态");
  items.push_back("申请延长报名期限");
  items.push_back("提交关键信息变更");
  items.push_back("查看我的活动列表");
  while (true) {
    int c = ui::Choose("界面2  "
        "活动管理（" + fa_.WhoText() + "）", items);
    if (c == 0) return;
    if (c == 1) {
      DraftFlow();
    } else if (c == 2) {
      ui::ShowResult(fa_.activity()->submitForReview(
          ui::ReadLong("活动编号：", 1, 999999)));
    } else if (c == 3) {
      QuotaFlow();
    } else if (c == 4) {
      int64_t tid = ui::ReadLong("票种编号：", 1, 999999);
      bool stop = ui::ReadYesNo("设为停售（否则恢复开售）");
      TicketType* t = fa_.repo()->FindTicketType(tid);
      if (t == NULL) continue;
      t->stopped = stop;
      t->version += 1;
      fa_.repo()->PutTicketType(*t);
      fa_.audit()->append(LogEntry(LOG_QUOTA_ADJUST, fa_.session().accountId,
                                   str::Num(tid), stop ? "停售" : "恢复开"
                                       "售",
                                   t->name));
      ui::Show(stop ? "已停售，"
          "旧页面提交将因版本失配被拒" : "已恢复开售");
    } else if (c == 5) {
      CancelActivityFlow();
    } else if (c == 6) {
      int64_t aid = ui::ReadLong("活动编号：", 1, 999999);
      std::string phone = ui::ReadLine("检票人员手机号：");
      Account* ck = fa_.repo()->FindByPhone(phone);
      if (ck == NULL) {
        ui::Show("账号不存在");
        continue;
      }
      ui::ShowResult(static_cast<ActivityManageService*>(fa_.activity())
                         ->grantChecker(fa_.session().accountId, ck->accountId,
                                        aid, ui::ReadYesNo("是否为撤销授"
                                            "权")));
    } else if (c == 7) {
      Organizer* o = static_cast<Organizer*>(me);
      ui::ShowKeyValue("资质状"
          "态", QualificationStatusName(o->qualification));
      if (o->qualification != QUAL_APPROVED) QualificationFlow();
    } else if (c == 8) {
      ExtensionFlow();
    } else if (c == 9) {
      KeyChangeFlow();
    } else if (c == 10) {
      std::vector<std::vector<std::string> > rows;
      std::vector<Activity*> all = fa_.repo()->Activities();
      for (size_t i = 0; i < all.size(); ++i) {
        if (all[i]->organizerId != fa_.session().accountId &&
            me->role != ROLE_ADMIN) {
          continue;
        }
        std::vector<std::string> r;
        r.push_back(str::Num(all[i]->activityId));
        r.push_back(all[i]->title);
        r.push_back(ActivityStatusName(all[i]->status));
        r.push_back(ServerClock::Format(all[i]->enrollEndTime));
        r.push_back(str::Num(all[i]->version));
        rows.push_back(r);
      }
      ui::ShowTable(std::vector<std::string>{"编"
          "号", "名称", "状态", "截止",
                                            "版本"},
                    rows);
      ui::Pause();
    }
  }
}

void ConsoleApp::QualificationFlow() {
  std::string materials = ui::ReadLine("提交材料说明（社团证明/"
      "场地许可等）：");
  ui::ShowResult(fa_.review()->submitQualification(fa_.session().accountId,
                                                  materials));
  ui::Pause();
}

void ConsoleApp::ExtensionFlow() {
  int64_t id = ui::ReadLong("活动编号：", 1, 999999);
  int64_t nd = ui::ReadDeadline("申请延长到（分钟数或时刻）：");
  std::string reason = ui::ReadLine("理由：");
  ui::ShowResult(fa_.review()->applyExtension(id, fa_.session().accountId, nd,
                                             reason));
  ui::Pause();
}

void ConsoleApp::KeyChangeFlow() {
  int64_t id = ui::ReadLong("活动编号：", 1, 999999);
  std::string field = ui::Ask("变更项（活动名称/活动地点/"
      "活动简介）", "活动地点");
  std::string oldv = ui::ReadLine("原值：");
  std::string newv = ui::ReadLine("新值：");
  bool critical = ui::ReadYesNo("是否关键信息（"
      "影响已报名人员）");
  ui::ShowResult(fa_.review()->submitKeyChange(id, field, oldv, newv, critical,
                                              fa_.session().accountId));
  ui::Pause();
}

// ---------------- 界面6 签到台 ----------------

void ConsoleApp::ScreenCheckinDesk() {
  Account* me = fa_.repo()->FindAccount(fa_.session().accountId);
  if (me == NULL || (me->role != ROLE_TICKET_CHECKER &&
                     me->role != ROLE_ADMIN)) {
    ui::Show("本界面仅对检票人员或管理员开放（REQ-025）");
    return;
  }
  while (true) {
    int c = ui::Choose("界面6  签到核验台",
                       std::vector<std::string>{"核验入场码/编号/"
                           "姓名后四位",
                                                "提交撤销签到申请",
                                                "查看本场签到统计"});
    if (c == 0) return;
    if (c == 1) {
      std::string key = ui::ReadLine("输入：");
      VerifyResult v = fa_.checkin()->verify(key, fa_.session().accountId);
      ui::ShowResult(v.base);
      if (!v.candidates.empty()) {
        ui::Show("命中多条记录，请点选其一：");
        ui::ShowLines(v.candidates);
      }
      if (!v.enrollNo.empty()) {
        ui::ShowKeyValue("姓名", v.name);
        ui::ShowKeyValue("手机号", v.phoneMasked);
        ui::ShowKeyValue("票种", v.ticketName);
        ui::ShowKeyValue("记录状态", v.statusText);
        if (v.alreadyCheckedIn) ui::Show("  [提示] 该票已核验过，"
            "未重复计数");
      }
    } else if (c == 2) {
      std::string no = ui::ReadLine("报名编号：");
      std::string reason = ui::ReadLine("撤销理由（必填）：");
      ui::ShowResult(fa_.checkin()->applyRevoke(no, reason,
                                               fa_.session().accountId));
    } else {
      int total = 0;
      int checked = 0;
      int64_t aid = ui::ReadLong("活动编号：", 1, 999999);
      static_cast<CheckinService*>(fa_.checkin())->CheckinStats(aid, &total,
                                                               &checked);
      ui::ShowKeyValue("应到", str::Num(total));
      ui::ShowKeyValue("已签到", str::Num(checked));
      ui::ShowKeyValue("签到率",
                       total == 0
                           ? "-"
                           : str::Num(checked * 100 / total) + "%");
    }
    ui::Blank();
  }
}

// ---------------- 界面7 名单与统计 ----------------

void ConsoleApp::RosterFilterFlow() {
  RosterFilter f;
  f.activityId = ui::ReadLong("活动编号：", 1, 999999);
  f.sessionId = ui::ReadLong("场次编号（0 表示全部）：", 0, 999999);
  f.ticketTypeId = ui::ReadLong("票种编号（0 表示全部）"
      "：", 0, 999999);
  f.statusNames = ui::Ask("状态（全部/已确认/已签到/候补中/"
      "已取消...）", "全部");
  ExportSnapshot snap;
  Result r = fa_.exportService()->exportRoster(f, fa_.session().accountId,
      &snap);
  ui::ShowResult(r);
  if (!r.ok) return;
  std::string path;
  ui::ShowResult(fa_.exportService()->download(r.refId, fa_.session().accountId,
                                              &path));
  ui::Show("快照文件：" + snap.filePath);
  ui::Show("数据时点：" + ServerClock::Format(snap.dataTimePoint) +
           "，行数：" + str::Num(snap.rowCount));
  ui::Pause();
}

void ConsoleApp::ScreenRoster() {
  Account* me = fa_.repo()->FindAccount(fa_.session().accountId);
  if (me == NULL || (me->role != ROLE_ORGANIZER && me->role != ROLE_ADMIN)) {
    ui::Show("本界面仅对组织者或管理员开放");
    return;
  }
  while (true) {
    int c = ui::Choose("界面7  名单、统计与导出",
                       std::vector<std::string>{"按四级筛选查看名单",
                                                "名额守恒与统计",
                                                "导出快照并下载",
                                                "应退款名单",
                                                "查看历史快照"});
    if (c == 0) return;
    int64_t aid = ui::ReadLong("活动编号：", 1, 999999);
    if (c == 1) {
      RosterFilter f;
      f.activityId = aid;
      f.sessionId = ui::ReadLong("场次编号（0 全部）：", 0, 999999);
      f.ticketTypeId = ui::ReadLong("票种编号（0 全部）：", 0, 999999);
      f.statusNames = ui::Ask("状态筛选", "全部");
      std::vector<std::vector<std::string> > rows;
      std::vector<Enrollment*> all = fa_.repo()->EnrollmentsOfActivity(aid);
      for (size_t i = 0; i < all.size(); ++i) {
        if (f.sessionId != 0 && all[i]->sessionId != f.sessionId) continue;
        if (f.ticketTypeId != 0 && all[i]->ticketTypeId != f.ticketTypeId) {
          continue;
        }
        if (!f.statusNames.empty() && f.statusNames != "全部" &&
            f.statusNames != EnrollmentStatusName(all[i]->status)) {
          continue;
        }
        EnrollmentRow r = fa_.RowOf(*all[i], VIEW_ROSTER);
        std::vector<std::string> line;
        line.push_back(r.enrollNo);
        line.push_back(r.name);
        line.push_back(r.phoneDisplay);
        line.push_back(r.ticketName);
        line.push_back(r.statusText);
        line.push_back(r.amountText);
        line.push_back(r.extra);
        rows.push_back(line);
        if (rows.size() >= static_cast<size_t>(limits::kQueryPageSize)) break;
      }
      ui::ShowTable(std::vector<std::string>{"编号", "姓名", "手机"
          "号", "票种",
                                            "状态", "金额", "备注"},
                    rows);
      ui::Show("（名单里手机号一律脱敏，REQ-029；一屏 " +
               str::Num(limits::kQueryPageSize) + " 条）");
    } else if (c == 2) {
      std::vector<ExportService::Stats> stats;
      if (!static_cast<ExportService*>(fa_.exportService())->StatsOf(aid,
          &stats)) {
        ui::Show("该活动还没有票种");
        continue;
      }
      for (size_t i = 0; i < stats.size(); ++i) {
        ui::Show("  " + stats[i].equation);
        std::ostringstream os;
        os << "      候补 " << stats[i].waitlisted << " 人，已签到 "
           << stats[i].checkedIn << "，"
               "缺席 " << stats[i].absent << "，取消 "
           << stats[i].canceled << "，已退 " << stats[i].refunded;
        ui::Show(os.str());
      }
      ConsistencyReport rep = fa_.capacity()->reconcile(aid);
      ui::Show("  " + rep.Summary());
      ui::ShowLines(rep.details);
    } else if (c == 3) {
      RosterFilterFlow();
      continue;
    } else if (c == 4) {
      std::vector<RefundRecord> rf = fa_.repo()->Refunds(aid, false);
      ui::Show("应退 " + str::Num(rf.size()) + " 条");
      for (size_t i = 0; i < rf.size(); ++i) {
        ui::Show("  " + rf[i].enrollNo + "  " + str::Yuan(rf[i].amount) + "  " +
                 (rf[i].marked ? "已退" : "待退（"
                     "线下办理后标记）"));
      }
      if (ui::ReadYesNo("全部标记为已退")) {
        for (size_t i = 0; i < rf.size(); ++i) {
          rf[i].marked = true;
          rf[i].markTime = ServerClock::Instance().Now();
          fa_.repo()->PutRefund(rf[i]);
        }
        ui::Show("已标记");
      }
    } else {
      std::vector<ExportSnapshot> ss = fa_.repo()->Snapshots(aid);
      for (size_t i = 0; i < ss.size(); ++i) {
        ui::Show("  " + ss[i].snapshotId + "  " +
                 ServerClock::Format(ss[i].dataTimePoint) + "  " +
                 str::Num(ss[i].rowCount) + " 行  下载截止 " +
                 (ServerClock::Instance().Now() > ss[i].downloadExpireTime
                      ? "已过期"
                      : ServerClock::Format(ss[i].downloadExpireTime)));
      }
      if (!ss.empty()) {
        std::string sid = ui::ReadLine("输入快照编号尝试下载：");
        std::string path;
        ui::ShowResult(fa_.exportService()->download(sid,
                                                   fa_.session().accountId,
                                                   &path));
      }
    }
    ui::Pause();
  }
}
