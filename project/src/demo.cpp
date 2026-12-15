// 演示脚本：把九个界面背后的关键路径串成一次可回放的
// 运行记录。
// 每一步都调用真实的服务接口，输出就是终端里看到的文
// 本（报告第 5 章）。
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "api/facade.h"
#include "common/clock.h"
#include "common/crypto.h"
#include "infra/seed.h"
#include "infra/store.h"
#include "ui/console.h"

namespace {

Facade& FA() { return Facade::Instance(); }

void Step(int n, const std::string& what) {
  ui::Blank();
  std::ostringstream os;
  os << "【步骤 " << n << "】" << what;
  ui::Show(os.str());
  ui::Rule();
}

void Note(const std::string& text) { ui::Show("  · " + text); }

void ShowCard(const ActivityCard& c) {
  ui::ShowKeyValue("活动", c.title + "（"
      "编号 " + str::Num(c.activityId) + "）");
  ui::ShowKeyValue("状态", c.statusText);
  ui::ShowKeyValue("报名窗口", c.enrollWindow);
  ui::ShowKeyValue("距截止", c.deadlineText);
  ui::ShowLines(c.ticketLines);
}

EnrollCommand MakeCommand(int64_t participantId, int64_t ticketTypeId,
                          int qty, const std::string& token, int version,
                          bool waitlist) {
  EnrollCommand cmd;
  TicketType* t = FA().repo()->FindTicketType(ticketTypeId);
  cmd.participantId = participantId;
  cmd.ticketTypeId = ticketTypeId;
  cmd.sessionId = t == NULL ? 0 : t->sessionId;
  cmd.quantity = qty;
  cmd.requestToken = token;
  cmd.pageVersion = version;
  cmd.joinWaitlistIfFull = waitlist;
  Account* a = FA().repo()->FindAccount(participantId);
  cmd.name = a == NULL ? "未知" : a->displayName;
  cmd.phone = a == NULL ? "13800000000" : a->phone;
  return cmd;
}

void ShowEnroll(const EnrollResult& r) {
  ui::ShowResult(r.base);
  if (!r.enrollNo.empty()) {
    std::ostringstream os;
    os << "  · 编号 " << r.enrollNo << "  状态 "
       << EnrollmentStatusName(r.status);
    if (r.position > 0) os << "  候补位次 " << r.position;
    if (r.amount > 0) os << "  金额 " << str::Yuan(r.amount);
    ui::Show(os.str());
  }
}

void TicketSnapshot(int64_t ticketTypeId) {
  TicketType* t = FA().repo()->FindTicketType(ticketTypeId);
  if (t == NULL) return;
  TicketCounters c = FA().repo()->Counters(ticketTypeId);
  std::ostringstream os;
  os << "  · "
      "票种「" << t->name << "」总数"
          " " << c.total << " 剩余 " << c.remaining
     << " 已确认 " << c.confirmed << " 待支付 " << c.pendingPay << " "
         "递补待确认 "
     << c.replacementPending << " 候补 " << c.waitlisted
     << " "
         "守恒残差 " << CapacityRule::Residual(c.total, c.remaining,
             c.confirmed,
                                              c.pendingPay,
                                              c.replacementPending);
  ui::Show(os.str());
}

}  // namespace

int RunDemo(const std::string& dataDir) {
  ui::InitConsole();
  FA().repo()->SetDataDir(dataDir);
  FA().Rebuild();
  SeedInfo seed = LoadSeedData(FA().repo());

  ui::Title("演示开始：装载演示数据");
  std::ostringstream os;
  os << "账号 " << seed.accounts << " 个，活动 " << seed.activities
     << " 个，"
         "场次 " << seed.sessions << " 个，票种 " << seed.ticketTypes
     << " 个，报名记录 " << seed.enrollments << " 条";
  ui::Show(os.str());
  ui::Show("服务器时间"
      "：" + ServerClock::Format(ServerClock::Instance().Now()));

  Step(1, "界面1 登录：口令校验、连续失败锁定、解锁");
  ui::ShowResult(FA().Login("13800000001", "123456"));
  Note("故意输错 5 次看锁定阈值（REQ-028）");
  FA().Login("13800000005", "wrong-1");
  FA().Login("13800000005", "wrong-2");
  FA().Login("13800000005", "wrong-3");
  FA().Login("13800000005", "wrong-4");
  ui::ShowResult(FA().Login("13800000005", "wrong-5"));
  ui::ShowResult(FA().Login("13800000005", "123456"));
  FA().Logout();
  Note("管理员解锁后再登录");
  FA().Login("10000000001", "adm123456");
  FA().UnlockAccount("13800000005", 1001);
  ui::ShowResult(FA().Login("13800000005", "123456"));
  FA().Logout();

  Step(2, "界面3/4 报名正常路径：免费票直接确认，"
      "收费票转待支付");
  FA().Login("13800000001", "123456");
  ShowCard(FA().CardOf(seed.activityOpen));
  Note("赵磊在该票种还没有记录，先走一遍正常报名");
  FormToken f1 = FA().enrollment()->openForm(6001, seed.ticketFree, 3004);
  EnrollResult r1 = FA().enrollment()->submit(
      MakeCommand(3004, seed.ticketFree, 1, f1.requestToken, f1.pageVersion,
                  false));
  ShowEnroll(r1);
  FormToken f2 = FA().enrollment()->openForm(6001, seed.ticketPaid, 3001);
  ShowEnroll(FA().enrollment()->submit(
      MakeCommand(3001, seed.ticketPaid, 2, f2.requestToken, f2.pageVersion,
                  false)));
  TicketSnapshot(seed.ticketFree);
  TicketSnapshot(seed.ticketPaid);

  Step(3, "八类拒绝场景逐一触发（REQ-033 的验收方法）");
  Note("参赛名额 5 张已在演示数据里售完，"
      "观众乙来报就是名额已满");
  FormToken f = FA().enrollment()->openForm(6002, seed.ticketTiny, 3007);
  EnrollResult e1 = FA().enrollment()->submit(
      MakeCommand(3007, seed.ticketTiny, 1, FA().repo()->NextToken(),
                  f.pageVersion, false));
  ui::Show("① 名额已满 "
      "→ " + e1.base.message + " / " + e1.base.nextStep);

  Activity limited(5005, 2001, "限时讲座："
      "截止后不再受理", "讲座", "计算机学院",
                   "东校区", ServerClock::Instance().Now(),
                   ServerClock::Instance().Now() + 5 * ServerClock::kMinute);
  limited.status = ACT_ENROLLING;
  FA().repo()->PutActivity(limited);
  ActivitySession ls(6005, 5005, 1, ServerClock::Instance().Now() +
      ServerClock::kDay,
                     ServerClock::Instance().Now() + ServerClock::kDay +
                         ServerClock::kHour, "线上直播间");
  FA().repo()->PutSession(ls);
  TicketType lt(7005, 6005, "线上席位", 50, 0, 2, true);
  lt.activityId = 5005;
  FA().repo()->PutTicketType(lt);
  FormToken f3 = FA().enrollment()->openForm(6005, 7005, 3002);
  ServerClock::Instance().Advance(10 * ServerClock::kMinute);
  EnrollResult e2 = FA().enrollment()->submit(
      MakeCommand(3002, 7005, 1, f3.requestToken, f3.pageVersion, false));
  ui::Show("② 报名已截止 "
      "→ " + e2.base.message + " / " + e2.base.nextStep);
  ui::Show("  · 截止判定取服务器时间，"
      "界面本地时间不参与（REQ-010）");

  FormToken f4 = FA().enrollment()->openForm(6001, seed.ticketPaid, 3004);
  EnrollResult e3 = FA().enrollment()->submit(
      MakeCommand(3004, seed.ticketPaid, 3, f4.requestToken, f4.pageVersion,
                  false));
  ui::Show("③ 超过限购 "
      "→ " + e3.base.message + " / " + e3.base.nextStep);

  EnrollCommand bad = MakeCommand(3005, seed.ticketFree, 1,
                                  FA().repo()->NextToken(), f4.pageVersion,
                                  false);
  bad.phone = "1234abc8888";
  EnrollResult e4 = FA().enrollment()->submit(bad);
  ui::Show("④ 手机号非法 "
      "→ " + e4.base.message + " / " + e4.base.nextStep);

  TicketType* paid = FA().repo()->FindTicketType(seed.ticketPaid);
  paid->version += 1;   //
      // 组织者改了票档，页面版本随之失效（REQ-023）
  FA().repo()->PutTicketType(*paid);
  EnrollResult e5 = FA().enrollment()->submit(
      MakeCommand(3005, seed.ticketPaid, 1, FA().repo()->NextToken(),
                  f4.pageVersion, false));
  ui::Show("⑤ 版本失配 "
      "→ " + e5.base.message + " / " + e5.base.nextStep);

  TicketType* tfree = FA().repo()->FindTicketType(seed.ticketFree);
  tfree->stopped = true;
  tfree->version += 1;
  FA().repo()->PutTicketType(*tfree);
  FormToken f5 = FA().enrollment()->openForm(6001, seed.ticketFree, 3003);
  EnrollResult e6 = FA().enrollment()->submit(
      MakeCommand(3003, seed.ticketFree, 1, f5.requestToken, f5.pageVersion,
                  false));
  ui::Show("⑥ 票种已停售 "
      "→ " + e6.base.message + " / " + e6.base.nextStep);
  tfree->stopped = false;
  tfree->version += 1;
  FA().repo()->PutTicketType(*tfree);

  std::string sameToken = FA().repo()->NextToken();
  FormToken f6 = FA().enrollment()->openForm(6001, seed.ticketFree, 3003);
  EnrollResult e7a = FA().enrollment()->submit(
      MakeCommand(3003, seed.ticketFree, 1, sameToken, f6.pageVersion, false));
  EnrollResult e7b = FA().enrollment()->submit(
      MakeCommand(3003, seed.ticketFree, 1, sameToken, f6.pageVersion, false));
  ui::Show("⑦ 重复提交 → "
      "第一次 " + e7a.base.message + "；第二次 " +
           e7b.base.message + "（"
               "返回原记录 " + e7b.base.refId + "，未新增）");

  EnrollResult e8 = FA().enrollment()->cancel(r1.enrollNo, 3005, "替别人取"
      "消");
  ui::Show("⑧ 越权操作 "
      "→ " + e8.base.message + " / " + e8.base.nextStep);

  Step(4, "界面5 候补与递补：取消释放名额 → 队列首位锁定 "
      "→ 超时顺延");
  EnrollResult w1 = FA().enrollment()->submit(
      MakeCommand(3007, seed.ticketTiny, 1, FA().repo()->NextToken(),
                  f.pageVersion, true));
  ShowEnroll(w1);
  EnrollResult w2 = FA().enrollment()->joinWaitlist(seed.ticketTiny, 3006,
                                      FA().repo()->NextToken());
  ui::Show("  · 主动加入候补 "
      "→ " + w2.base.message + "，" + w2.base.nextStep);
  TicketSnapshot(seed.ticketTiny);
  std::vector<Enrollment*> mine = FA().repo()->EnrollmentsOfParticipant(3001);
  std::string cancelNo;
  for (size_t i = 0; i < mine.size(); ++i) {
    if (mine[i]->ticketTypeId == seed.ticketTiny &&
        mine[i]->status == ENR_CONFIRMED) {
      cancelNo = mine[i]->enrollNo;
      break;
    }
  }
  if (cancelNo.empty()) cancelNo = "E-10106";
  ui::Show("  · 已确认者 " + cancelNo + " 取消报名");
  ShowEnroll(FA().enrollment()->cancel(cancelNo, 3001, "临时有事"));
  TicketSnapshot(seed.ticketTiny);
  ui::Show("  · 名额释放后队首被锁定，"
      "通知写入该候补者的站内消息：");
  WaitlistQueue& headQ = FA().repo()->QueueOf(seed.ticketTiny);
  std::vector<Enrollment*> check = FA().repo()->EnrollmentsOfTicket(
      seed.ticketTiny);
  int64_t promotedPid = 0;
  for (size_t i = 0; i < check.size(); ++i) {
    if (check[i]->status == ENR_REPLACEMENT_PENDING) {
      promotedPid = check[i]->participantId;
      break;
    }
  }
  std::vector<Notice*> ns = promotedPid == 0
                                ? std::vector<Notice*>()
                                : FA().repo()->NoticesOf(promotedPid, true);
  for (size_t i = 0; i < ns.size() && i < 2; ++i) {
    ui::Show("      [" + std::string(NoticeTypeName(ns[i]->type)) + "] " +
             ns[i]->body);
  }
  (void)headQ;
  Enrollment* promoted = NULL;
  std::vector<Enrollment*> cand = FA().repo()->EnrollmentsOfTicket(
      seed.ticketTiny);
  for (size_t j = 0; j < cand.size(); ++j) {
    if (cand[j]->status == ENR_REPLACEMENT_PENDING) {
      promoted = cand[j];
      break;
    }
  }
  if (promoted != NULL) {
    std::string no = promoted->enrollNo;
    int64_t pid = promoted->participantId;
    Note("故意让首位超时（推进服务器时间 31 分钟）再扫描");
    ServerClock::Instance().Advance(31 * ServerClock::kMinute);
    int swept = FA().job()->sweepReplacementTimeout();
    ui::Show("  · "
        "定时任务顺延 " + str::Num(swept) + " 条，" + no + " 记 1 "
            "次逾期");
    TicketSnapshot(seed.ticketTiny);
    Note("第二位同样超时，连续两次逾期者本轮不再递补（"
        "REQ-021）");
    cand = FA().repo()->EnrollmentsOfTicket(seed.ticketTiny);
    for (size_t j = 0; j < cand.size(); ++j) {
      if (cand[j]->status == ENR_REPLACEMENT_PENDING) {
        no = cand[j]->enrollNo;
        pid = cand[j]->participantId;
        break;
      }
    }
    ServerClock::Instance().Advance(31 * ServerClock::kMinute);
    FA().job()->sweepReplacementTimeout();
    WaitlistQueue& q = FA().repo()->QueueOf(seed.ticketTiny);
    ui::Show("  · " + no + " 逾期第 2 次，"
        "该参与者本轮被移出递补序列：" +
             std::string(q.Blocked(pid) ? "是" : "否"));
    TicketSnapshot(seed.ticketTiny);
  }

  Step(5, "界面6 签到核验：正常、重复、姓名后四位多命中、"
      "越权");
  FA().Logout();
  FA().Login("13700000001", "chk123456");
  VerifyResult v1 = FA().checkin()->verify(r1.enrollNo, 4001);
  ui::ShowResult(v1.base);
  VerifyResult v2 = FA().checkin()->verify(r1.enrollNo, 4001);
  ui::Show("  · 重复核验 → " + v2.base.message);
  VerifyResult v3 = FA().checkin()->verify("众甲", 4001);
  ui::Show("  · "
      "姓名后四位命中 " + str::Num(v3.candidates.size()) + " 条：" +
           v3.base.message);
  ui::ShowLines(v3.candidates);
  std::vector<Enrollment*> tiny =
      FA().repo()->EnrollmentsOfActivity(seed.activityTiny);
  std::string other = tiny.empty() ? "" : tiny[0]->enrollNo;
  VerifyResult v4 = FA().checkin()->verify(other, 4001);
  ui::Show("  · 检票人员核验非授权活动 "
      "→ " + v4.base.message + " / " +
           v4.base.nextStep);

  Step(6, "界面8 撤销签到：检票人员只能申请，"
      "管理员审批并执行（REQ-011）");
  std::string revokeNo = SeedCheckedInEnrollment(FA().repo(), seed.activityOpen,
                                                "现场补录", "13800000011");
  ui::Show("  · 检票人员发现误签，先提交撤销申请：");
  ui::ShowResult(FA().checkin()->applyRevoke(revokeNo, "同一人重复核"
      "验", 4001));
  std::vector<RevokeRequest> pending = FA().repo()->RevokeRequests(true);
  if (!pending.empty()) {
    ui::Show("  · "
        "待处理申请 " + str::Num(pending.size()) + " 条，最早编号 " +
             str::Num(pending[0].id) + "，理由 " + pending[0].reason);
    Note("检票人员自行执行会被拒（REQ-011）：");
    ui::ShowResult(FA().checkin()->executeRevoke(pending[0].id, 4001));
  }
  FA().Logout();
  FA().Login("10000000001", "adm123456");
  std::vector<RevokeRequest> again = FA().repo()->RevokeRequests(true);
  if (!again.empty()) {
    ui::Show("  · 管理员执行撤销：");
    ui::ShowResult(FA().checkin()->executeRevoke(again[0].id, 1001));
  }

  Step(7, "界面2 名额调整的下限校验与界面7 的守恒对账（"
      "REQ-022、REQ-027）");
  AdjustResult ar = FA().activity()->adjustQuota(seed.ticketPaid, 2);
  ui::ShowResult(ar.base);
  ui::Show("  · 可行下限 " + str::Num(ar.lowerBound) + "（"
      "有效占用不能被打穿）");
  AdjustResult ok = FA().activity()->adjustQuota(seed.ticketPaid, 40);
  ui::ShowResult(ok.base);
  ConsistencyReport rep = FA().job()->reconcileAll();
  ui::Show("  · " + rep.Summary());
  ui::ShowLines(rep.details);

  Step(8, "界面7 名单快照：导出、时效内下载、时效后拒绝（"
      "REQ-013、REQ-029）");
  RosterFilter filter;
  filter.activityId = seed.activityOpen;
  filter.statusNames = "全部";
  ExportSnapshot snap;
  ui::ShowResult(FA().exportService()->exportRoster(filter, 1001, &snap));
  std::string path;
  ui::ShowResult(FA().exportService()->download(snap.snapshotId, 1001, &path));
  Note("推进 31 分钟后再下载同一个快照");
  ServerClock::Instance().Advance(31 * ServerClock::kMinute);
  ui::ShowResult(FA().exportService()->download(snap.snapshotId, 1001, &path));
  ui::ShowResult(FA().exportService()->download(snap.snapshotId, 3001, &path));
  ui::Show("  · 快照文件前四行：");
  std::ifstream in(snap.filePath.c_str());
  std::string line;
  for (int i = 0; i < 4 && std::getline(in, line); ++i) ui::Show("     "
      " " + line);

  Step(9, "日志写入故障注入：业务与日志同事务，"
      "失败整体回滚（REQ-015、REQ-032）");
  FA().repo()->BreakLogWrite(true);
  FormToken f7 = FA().enrollment()->openForm(6001, seed.ticketFree, 3011);
  TicketType* before = FA().repo()->FindTicketType(seed.ticketFree);
  int remainBefore = before->remainingCount;
  EnrollResult broken = FA().enrollment()->submit(
      MakeCommand(3011, seed.ticketFree, 1, f7.requestToken, f7.pageVersion,
                  false));
  ui::ShowResult(broken.base);
  before = FA().repo()->FindTicketType(seed.ticketFree);
  ui::Show("  · "
      "剩余名额回滚前 " + str::Num(remainBefore) + "，现在 " +
           str::Num(before->remainingCount) + "，记录条数未增加：" +
           (FA().repo()->FindByToken(f7.requestToken) == NULL ? "是" : "否"));
  Note("故障排除后用同一个请求标识重试，"
      "此时才真正扣减名额：");
  FA().repo()->BreakLogWrite(false);
  ShowEnroll(FA().enrollment()->submit(
      MakeCommand(3011, seed.ticketFree, 1, f7.requestToken, f7.pageVersion,
                  false)));

  Step(10, "界面2 活动取消：已签到不改状态，"
      "其余转已取消并进应退名单（REQ-012）");
  int64_t before2 = FA().repo()->Refunds(seed.activityOpen, false).size();
  ui::ShowResult(FA().activity()->cancelActivity(seed.activityOpen,
                                                 "场地临时封闭", 1001));
  ui::Show("  · 新增应退记录 " +
           str::Num(FA().repo()->Refunds(seed.activityOpen, false).size() -
                    before2) + " 条");
  int checkedIn = 0;
  std::vector<Enrollment*> after = FA().repo()->EnrollmentsOfActivity(
      seed.activityOpen);
  for (size_t i = 0; i < after.size(); ++i) {
    if (after[i]->status == ENR_CHECKED_IN) ++checkedIn;
  }
  ui::Show("  · "
      "活动取消后仍处于已签到状态 " + str::Num(checkedIn) +
           " 条（只标注中止，不改状态）");

  Step(11, "界面9 落盘与读回");
  ui::Show(FA().repo()->SaveAll(dataDir) ? "  · 已保存 14 "
      "张表到 " + dataDir
                                         : "  · 保存失败");
  ui::Show(FA().repo()->LoadAll(dataDir) ? "  · 读回成功，记录仍在"
                                         : "  · 读回失败");
  TicketSnapshot(seed.ticketTiny);

  ui::Title("演示结束");
  ui::Show("以上每一步都可在交互界面里手工复现：ticket.exe "
      "--ui");
  return 0;
}
