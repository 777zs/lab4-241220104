// 审核工作台（界面8）与运维界面（界面9）的实现，含撤销
// 签到的两级审批。
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "ui/console.h"
#include "ui/screens.h"

namespace {

void ListPending(const char* label, int64_t count) {
  ui::Show("  " + std::string(label) + "："
      "待处理 " + str::Num(count) + " 条");
}

std::string AskReview(int64_t id, const std::string& what) {
  std::cout << "  ---- " << what << " 编号 " << id << " ----" << std::endl;
  int c = ui::ReadInt("结论：1 通过  2 驳回（"
      "驳回须填理由）", 1, 2);
  std::string reason;
  if (c == 2) reason = ui::ReadLine("驳回理由：");
  return c == 1 ? "Y:" : "N:" + reason;
}

}  // namespace

void ConsoleApp::RevokeFlow() {
  std::vector<RevokeRequest> pending = fa_.repo()->RevokeRequests(true);
  if (pending.empty()) {
    ui::Show("当前没有待处理的撤销签到申请");
    return;
  }
  std::vector<std::vector<std::string> > rows;
  for (size_t i = 0; i < pending.size(); ++i) {
    std::vector<std::string> r;
    r.push_back(str::Num(pending[i].id));
    r.push_back(pending[i].enrollNo);
    r.push_back(str::Num(pending[i].applicantId));
    r.push_back(ServerClock::Format(pending[i].applyTime));
    r.push_back(pending[i].reason);
    r.push_back(pending[i].executed ? "已执行" : "待审批");
    rows.push_back(r);
  }
  ui::ShowTable(std::vector<std::string>{"申请号", "报名编"
      "号", "申请人",
                                        "申请时刻", "理由", "状态"},
                rows);
  int64_t id = ui::ReadLong("要执行的申请号（0 返回）"
      "：", 0, 999999);
  if (id == 0) return;
  // REQ-011：检票人员只能申请，管理员审批并执行；执行后
  // 名额不变
  ui::ShowResult(fa_.checkin()->executeRevoke(id, fa_.session().accountId));
}

void ConsoleApp::ScreenReviewDesk() {
  Account* me = fa_.repo()->FindAccount(fa_.session().accountId);
  if (me == NULL || me->role != ROLE_ADMIN) {
    ui::Show("审核工作台仅对管理员开放（REQ-002、REQ-004）");
    return;
  }
  std::vector<std::string> items;
  items.push_back("活动上线审核");
  items.push_back("组织者资质审核");
  items.push_back("延长报名期限审批");
  items.push_back("关键信息变更审批");
  items.push_back("撤销签到审批与执行");
  items.push_back("账号解锁");
  while (true) {
    int c = ui::Choose("界面8  审核工作台", items);
    if (c == 0) return;
    if (c == 1) {
      std::vector<Activity*> all = fa_.repo()->Activities();
      std::vector<std::vector<std::string> > rows;
      for (size_t i = 0; i < all.size(); ++i) {
        if (all[i]->status != ACT_PENDING_REVIEW) continue;
        std::vector<std::string> r;
        r.push_back(str::Num(all[i]->activityId));
        r.push_back(all[i]->title);
        r.push_back(all[i]->club);
        r.push_back(all[i]->campus);
        r.push_back(ServerClock::Format(all[i]->enrollEndTime));
        rows.push_back(r);
      }
      ListPending("待审核活动", rows.size());
      ui::ShowTable(std::vector<std::string>{"编"
          "号", "活动", "主办", "校区",
                                            "截止"},
                    rows);
      if (rows.empty()) continue;
      int64_t id = ui::ReadLong("活动编号：", 1, 999999);
      std::string verdict = AskReview(id, "活动上线");
      bool pass = verdict[0] == 'Y';
      ui::ShowResult(fa_.activity()->review(id, pass, verdict.substr(1),
                                           fa_.session().accountId));
    } else if (c == 2) {
      std::vector<QualificationReview> qs = fa_.repo()->Qualifications(true);
      for (size_t i = 0; i < qs.size(); ++i) {
        Account* o = fa_.repo()->FindAccount(qs[i].organizerId);
        ui::Show("  申请号 " + str::Num(qs[i].id) + "  组织者 " +
                 (o == NULL ? "?" : o->displayName) + "  "
                     "材料 " + qs[i].materials +
                 "  " + ServerClock::Format(qs[i].submitTime));
      }
      ListPending("资质申请", qs.size());
      if (qs.empty()) continue;
      int64_t id = ui::ReadLong("申请号：", 1, 999999);
      std::string verdict = AskReview(id, "组织者资质");
      ui::ShowResult(fa_.review()->reviewQualification(
          id, verdict[0] == 'Y', verdict.substr(1), fa_.session().accountId));
    } else if (c == 3) {
      std::vector<ExtensionRequest> es = fa_.repo()->Extensions(true);
      for (size_t i = 0; i < es.size(); ++i) {
        ui::Show("  申请号 " + str::Num(es[i].id) + "  活动 " +
                 str::Num(es[i].activityId) + "  延长至 " +
                 ServerClock::Format(es[i].newDeadline) + "  "
                     "理由 " + es[i].reason);
      }
      ListPending("延长申请", es.size());
      if (es.empty()) continue;
      int64_t id = ui::ReadLong("申请号：", 1, 999999);
      std::string verdict = AskReview(id, "延长报名");
      ui::ShowResult(fa_.review()->reviewExtension(
          id, verdict[0] == 'Y', verdict.substr(1), fa_.session().accountId));
    } else if (c == 4) {
      std::vector<KeyInfoChange> ks = fa_.repo()->KeyChanges(true);
      for (size_t i = 0; i < ks.size(); ++i) {
        ui::Show("  "
            "变更号 " + str::Num(ks[i].id) + "  " + ks[i].field + "：" +
                 ks[i].oldValue + " → " + ks[i].newValue +
                 (ks[i].critical ? "  [关键项，"
                     "批准后通知已报名人员]" : ""));
      }
      ListPending("信息变更", ks.size());
      if (ks.empty()) continue;
      int64_t id = ui::ReadLong("变更号：", 1, 999999);
      std::string verdict = AskReview(id, "关键信息变更");
      ui::ShowResult(fa_.review()->reviewKeyChange(
          id, verdict[0] == 'Y', verdict.substr(1), fa_.session().accountId));
    } else if (c == 5) {
      RevokeFlow();
    } else if (c == 6) {
      std::string phone = ui::ReadLine("要解锁的手机号：");
      fa_.UnlockAccount(phone, fa_.session().accountId);
      ui::Show("已提交解锁（若该账号处于锁定期，"
          "将立即恢复登录）");
    }
    ui::Pause();
  }
}

void ConsoleApp::LogQueryFlow() {
  // 类别名与 common.cpp 的 LogTypeName 一一对应，不另立口径（REQ-015）
  std::string type = ui::Ask("日志类别（全部/登录/注册/账号解锁/"
      "活动创建与变更/"
                         "活动审核/名额调整/报名提交/取消报名/递补确认/"
                         "收款与退款标记/签到核验/撤销签到/名单导出）",
                         "全部");
  std::string op = ui::Ask("操作人姓名（全部）", "全部");
  int64_t aid = ui::ReadLong("活动编号（0 不限）：", 0, 999999);
  int64_t from = ui::ReadDeadline("起始时间（"
      "分钟数表示回溯多少分钟，或时刻）：");
  int64_t to = ServerClock::Instance().Now();
  std::vector<LogEntry> logs = fa_.audit()->query(type, op, aid, from, to);
  ui::Show("  命中 " + str::Num(logs.size()) + " 条（审计日志只读，"
      "保留 " +
           str::Num(limits::kLogRetentionDays) + " 天，REQ-015、REQ-028）");
  std::vector<std::vector<std::string> > rows;
  size_t start = logs.size() > static_cast<size_t>(limits::kQueryPageSize)
                     ? logs.size() - limits::kQueryPageSize
                     : 0;
  for (size_t i = start; i < logs.size(); ++i) {
    Account* a = fa_.repo()->FindAccount(logs[i].operatorId);
    std::vector<std::string> r;
    r.push_back(str::Num(logs[i].logId));
    r.push_back(ServerClock::Format(logs[i].happenTime));
    r.push_back(LogTypeName(logs[i].type));
    r.push_back(a == NULL ? "系统" : a->displayName);
    r.push_back(logs[i].objectId);
    r.push_back(logs[i].result);
    r.push_back(logs[i].detail);
    rows.push_back(r);
  }
  ui::ShowTable(std::vector<std::string>{"序号", "时刻", "类别", "操作"
      "人",
                                        "对象", "结论", "详情"},
                rows);
}

void ConsoleApp::ScreenOps() {
  Account* me = fa_.repo()->FindAccount(fa_.session().accountId);
  if (me == NULL || me->role != ROLE_ADMIN) {
    ui::Show("运维界面对其他角色不可见（REQ-002）");
    return;
  }
  std::vector<std::string> items;
  items.push_back("推进服务器时间（演示时限类需求）");
  items.push_back("执行定时任务：截止控制/递补超时/"
      "缺席标记");
  items.push_back("全量名额守恒对账");
  items.push_back("注入日志写入故障（验证回滚）");
  items.push_back("查询操作日志");
  items.push_back("保存数据到磁盘 / 读回");
  items.push_back("查看后台通知与外部渠道队列");
  while (true) {
    int c = ui::Choose("界面9  运维（服务器时间 " +
                           ServerClock::Format(ServerClock::Instance().Now()) +
                           "）",
                       items);
    if (c == 0) return;
    if (c == 1) {
      int mins = ui::ReadInt("向前推进多少分钟：", 0, 100000);
      ServerClock::Instance().Advance(mins * ServerClock::kMinute);
      ui::Show("服务器时间已推进到 " +
               ServerClock::Format(ServerClock::Instance().Now()) +
               "（偏移 " + str::Num(ServerClock::Instance().Offset() /
                                    ServerClock::kMinute) + " 分钟）");
    } else if (c == 2) {
      std::vector<Activity*> all = fa_.repo()->Activities();
      int closed = 0;
      for (size_t i = 0; i < all.size(); ++i) {
        closed += fa_.job()->onDeadlinePassed(all[i]->activityId);
      }
      int swept = fa_.job()->sweepReplacementTimeout();
      int absent = fa_.job()->markAbsent();
      ui::ShowKeyValue("候补结束", str::Num(closed) + " 条");
      ui::ShowKeyValue("递补超时顺延", str::Num(swept) + " 条");
      ui::ShowKeyValue("标记缺席", str::Num(absent) + " 条");
    } else if (c == 3) {
      ConsistencyReport rep = fa_.job()->reconcileAll();
      ui::Show(rep.Summary());
      ui::ShowLines(rep.details);
    } else if (c == 4) {
      bool on = ui::ReadYesNo("打开日志写入故障注入");
      fa_.repo()->BreakLogWrite(on);
      ui::Show(on ? "已注入：此后任何业务写日志都会失败，"
          "事务应整体回滚"
                  : "已取消注入");
    } else if (c == 5) {
      LogQueryFlow();
      continue;
    } else if (c == 6) {
      if (ui::ReadYesNo("保存当前数据（否则尝试读回）")) {
        ui::Show(fa_.repo()->SaveAll(fa_.repo()->dataDir())
                     ? "已保存到 " + fa_.repo()->dataDir()
                     : "保存失败：目录不可写");
      } else {
        ui::Show(fa_.repo()->LoadAll(fa_.repo()->dataDir())
                     ? "已从 " + fa_.repo()->dataDir() + " 读回"
                     : "读回失败：没有找到数据文件");
      }
    } else {
      std::vector<std::string> lines =
          fa_.notify()->externalQueue();
      ui::Show("  外部渠道待发送队列（REQ-035 仅预留，"
          "本期不真实发送）");
      ui::ShowLines(lines);
    }
    ui::Pause();
  }
}
