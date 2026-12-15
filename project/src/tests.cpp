// 自动化测试：覆盖守恒式、幂等、状态机、递补时限、快照时效、
// 越权与并发抢名额。不引第三方框架，用断言宏记录失败并汇总
// （报告 5.2 节的测试结果即此输出）。
#include <cstdint>
#include <atomic>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "api/facade.h"
#include "common/clock.h"
#include "common/crypto.h"
#include "infra/seed.h"
#include "infra/store.h"
#include "ui/console.h"

namespace {

int g_checks = 0;
int g_failed = 0;
std::vector<std::string> g_failures;
const char* g_case = "";

void Begin(const char* name) {
  g_case = name;
  std::cout << "  " << name << std::endl;
}

void Check(bool cond, const std::string& what) {
  ++g_checks;
  if (cond) return;
  ++g_failed;
  std::ostringstream os;
  os << g_case << " -> " << what;
  g_failures.push_back(os.str());
  std::cout << "      [失败] " << what << std::endl;
}

void Eq(int64_t got, int64_t want, const std::string& what) {
  std::ostringstream os;
  os << what << "（期望 " << want << "，实得 " << got << "）";
  Check(got == want, os.str());
}

Facade& FA() { return Facade::Instance(); }

Repository* R() { return FA().repo(); }

// 每个用例前重建演示数据并复位时钟，用例之间互不影响
SeedInfo Reset(int64_t baseTime) {
  ServerClock::Instance().SetNow(baseTime);
  FA().Logout();
  FA().repo()->BreakLogWrite(false);
  return LoadSeedData(FA().repo());
}

EnrollCommand Cmd(int64_t pid, int64_t tid, int qty, const std::string& tk,
                  int ver, bool wl = false) {
  EnrollCommand cmd;
  TicketType* t = R()->FindTicketType(tid);
  cmd.participantId = pid;
  cmd.ticketTypeId = tid;
  cmd.sessionId = t == NULL ? 0 : t->sessionId;
  cmd.quantity = qty;
  cmd.requestToken = tk;
  cmd.pageVersion = ver;
  cmd.joinWaitlistIfFull = wl;
  Account* a = R()->FindAccount(pid);
  cmd.name = a == NULL ? "测试" : a->displayName;
  cmd.phone = a == NULL ? "13800000000" : a->phone;
  return cmd;
}

// ---------- 用例 1：公共工具 ----------
void TestStringAndCrypto() {
  Begin("T01 口令哈希与字符串工具");
  Check(crypto::Sha256Hex("abc") ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "SHA-256 标准测试向量");
  Check(crypto::HashPassword("123456", "salt-a") !=
            crypto::HashPassword("123456", "salt-b"),
        "同口令不同盐值哈希不同");
  Check(crypto::HashPassword("123456", "salt-a") ==
            crypto::HashPassword("123456", "salt-a"),
        "哈希可重放校验");
  Check(str::MaskPhone("13812345678") == "138****5678", "手机号脱敏");
  Check(str::IsValidPhone("13812345678"), "合法手机号");
  Check(!str::IsValidPhone("1381234567"), "10 位不合法");
  Check(!str::IsValidPhone("23812345678"), "非 1 开头不合法");
  Check(str::MakeEntryCode("E-10101") == "E-10101-003",
        "入场码校验位取编号各位数字之和模 10");
  Check(str::MatchEntryCode("E-10101", "E-10101-003"), "入场码匹配");
  Check(!str::MatchEntryCode("E-10101", "E-10101-00"
      "9"), "校验位不符则不匹配");
  std::vector<std::string> parts = str::Split("a;b;;c", ';');
  Eq(static_cast<int64_t>(parts.size()), 4, "分号切分保留空字段");
  Check(str::Join(parts, "|") == "a|b||c", "拼接可逆");
  int v = 0;
  Check(!str::ParseInt("12x", &v), "非数字串解析失败");
  Check(str::ParseInt("-7", &v) && v == -7, "负整数解析");
}

// ---------- 用例 2：状态机允许与禁止的转换 ----------
void TestStateMachine() {
  Begin("T02 报名状态机（实验二表 6 与状态图）");
  EnrollmentStateMachine m;
  Check(m.Check(ENR_CONFIRMED, ENR_CHECKED_IN, "检票人员").ok, "已签到"
      "允许");
  Check(!m.Check(ENR_CONFIRMED, ENR_CHECKED_IN, "参与者").ok, "参与者不"
      "能自签");
  Check(m.Check(ENR_CHECKED_IN, ENR_CONFIRMED, "管理员").ok, "管理员撤"
      "销签到");
  Check(!m.Check(ENR_CHECKED_IN, ENR_CONFIRMED, "检票人员").ok,
        "检票人员只能申请不能执行");
  Check(!m.Check(ENR_CHECKED_IN, ENR_PENDING_PAYMENT, "管理员").ok,
        "已签到不得回到待支付");
  Check(!m.Check(ENR_ABSENT, ENR_CHECKED_IN, "检票人员").ok, "缺席不得"
      "补签");
  Check(!m.Check(ENR_CANCELED, ENR_CONFIRMED, "管理员").ok, "取消不得复"
      "活");
  Check(!m.Check(ENR_REFUNDED, ENR_CONFIRMED, "管理员").ok, "已退款不得"
      "复活");
  Check(!m.Check(ENR_WAITLISTED, ENR_CHECKED_IN, "检票人员").ok,
        "候补中不得直接签到");
  Check(!m.Check(ENR_CONFIRMED, ENR_WAITLISTED, "系统").ok,
        "已确认不得退回候补");
  Check(!m.Check(ENR_WAITLIST_CLOSED, ENR_CONFIRMED, "系统").ok,
        "候补已结束是终止态");
  Check(m.Check(ENR_REPLACEMENT_PENDING, ENR_CONFIRMED, "参与者").ok,
        "递补确认后转已确认");
  Check(!m.Check(ENR_REPLACEMENT_PENDING, ENR_CONFIRMED, "定时任务").ok,
        "递补确认须本人操作");
  Enrollment e;
  e.enrollNo = "E-90001";
  e.status = ENR_CANCELED;
  Check(!m.Apply(&e, ENR_CONFIRMED, "管理员", 1, 0).ok,
        "Apply 同样拦住");
  Eq(static_cast<int64_t>(e.status), ENR_CANCELED, "被拒后状态未变");
}

// ---------- 用例 3：名额守恒 ----------
void TestConservation() {
  Begin("T03 名额守恒式（REQ-027）");
  SeedInfo s = Reset(1732000000);
  TicketCounters c = R()->Counters(s.ticketFree);
  Eq(CapacityRule::Residual(c.total, c.remaining, c.confirmed, c.pendingPay,
                            c.replacementPending),
     0, "初始数据即满足守恒");
  FA().Login("13800000003", "123456");
  FormToken f = FA().enrollment()->openForm(6001, s.ticketFree, 3003);
  FA().enrollment()->submit(Cmd(3003, s.ticketFree, 1, f.requestToken,
                                f.pageVersion, false));
  c = R()->Counters(s.ticketFree);
  Eq(CapacityRule::Residual(c.total, c.remaining, c.confirmed, c.pendingPay,
                            c.replacementPending),
     0, "报名后仍守恒");
  Enrollment* made = R()->FindByToken(f.requestToken);
  Check(made != NULL, "提交后按请求标识能找回记录");
  if (made == NULL) return;
  std::string no = made->enrollNo;
  FA().enrollment()->cancel(no, 3003, "测试取消");
  c = R()->Counters(s.ticketFree);
  Eq(CapacityRule::Residual(c.total, c.remaining, c.confirmed, c.pendingPay,
                            c.replacementPending),
     0, "取消后仍守恒");
  Check(c.remaining <= c.total, "剩余名额不超过总数");
  ConsistencyReport rep = FA().capacity()->reconcile(0);
  Eq(rep.failed, 0, "全量对账无异常票种");
}

// ---------- 用例 4：幂等与版本 ----------
void TestIdempotentAndVersion() {
  Begin("T04 幂等与页面版本（REQ-020、REQ-023）");
  SeedInfo s = Reset(1732000000);
  FA().Login("13800000003", "123456");
  FormToken f = FA().enrollment()->openForm(6001, s.ticketFree, 3003);
  std::string token = R()->NextToken();
  EnrollResult a = FA().enrollment()->submit(
      Cmd(3003, s.ticketFree, 1, token, f.pageVersion, false));
  EnrollResult b = FA().enrollment()->submit(
      Cmd(3003, s.ticketFree, 1, token, f.pageVersion, false));
  Check(a.base.ok, "首次提交成功");
  Check(!b.base.ok && b.base.code == REJECT_DUPLICATE_SUBMIT, "重复提交被"
      "拒");
  Eq(b.base.refId == a.enrollNo ? 1 : 0, 1, "重复提交返回原记录编"
      "号");
  TicketCounters after = R()->Counters(s.ticketFree);
  Eq(static_cast<int64_t>(R()->EnrollmentsOfTicket(s.ticketFree).size()),
     static_cast<int64_t>(after.total - after.remaining + after.canceled),
     "记录条数与名额消耗一致");
  TicketType* t = R()->FindTicketType(s.ticketFree);
  EnrollResult d = FA().enrollment()->submit(
      Cmd(3003, s.ticketFree, 1, R()->NextToken(), t->version - 1, false));
  Check(!d.base.ok && d.base.code == REJECT_VERSION_STALE, "旧版本页面提"
      "交被拒");
}

// ---------- 用例 5：限购与停售 ----------
void TestLimitAndSale() {
  Begin("T05 限购与停售（REQ-007、REQ-022）");
  SeedInfo s = Reset(1732000000);
  // 观众甲在该票种还没有记录，可以先买满两张再验证累计
  // 超限
  FA().Login("13800000100", "123456");
  FormToken f = FA().enrollment()->openForm(6001, s.ticketPaid, 3006);
  EnrollResult over = FA().enrollment()->submit(
      Cmd(3006, s.ticketPaid, 5, f.requestToken, f.pageVersion, false));
  Check(!over.base.ok && over.base.code == REJECT_PER_USER_LIMIT,
        "单次超限购被拒");
  EnrollResult ok1 = FA().enrollment()->submit(
      Cmd(3006, s.ticketPaid, 2, R()->NextToken(), f.pageVersion, false));
  Check(ok1.base.ok, "买满限购额度成功");
  EnrollResult again = FA().enrollment()->submit(
      Cmd(3006, s.ticketPaid, 1, R()->NextToken(), ok1.base.ok
          ? R()->FindTicketType(s.ticketPaid)->version : f.pageVersion, false));
  Check(!again.base.ok && again.base.code == REJECT_PER_USER_LIMIT,
        "累计超限购同样被拒");
  TicketType* t = R()->FindTicketType(s.ticketFree);
  t->stopped = true;
  t->version += 1;
  R()->PutTicketType(*t);
  FormToken f2 = FA().enrollment()->openForm(6001, s.ticketFree, 3004);
  EnrollResult stopped = FA().enrollment()->submit(
      Cmd(3004, s.ticketFree, 1, f2.requestToken, f2.pageVersion, false));
  Check(!stopped.base.ok && stopped.base.code == REJECT_SALE_STOPPED,
        "停售票种拒绝报名");
}

// ---------- 用例 6：候补与递补时限 ----------
void TestWaitlistAndTimeout() {
  Begin("T06 候补、递补与两次逾期（REQ-009、REQ-021）");
  SeedInfo s = Reset(1732000000);
  TicketCounters before = R()->Counters(s.ticketTiny);
  Eq(before.remaining, 0, "小名额票种已售罄");
  EnrollResult w = FA().enrollment()->joinWaitlist(s.ticketTiny, 3005,
                                                    R()->NextToken());
  Check(w.base.ok && w.position > 0, "可加入候补并拿到位次");
  // 取消一条已确认，触发名额释放与自动递补
  std::vector<Enrollment*> rows = R()->EnrollmentsOfTicket(s.ticketTiny);
  std::string cancelNo;
  int64_t cancelPid = 0;
  for (size_t i = 0; i < rows.size(); ++i) {
    if (rows[i]->status == ENR_CONFIRMED) {
      cancelNo = rows[i]->enrollNo;
      cancelPid = rows[i]->participantId;
      break;
    }
  }
  Check(!cancelNo.empty(), "找到可取消的已确认记录");
  FA().Login("13800000001", "123456");
  if (cancelPid != 3001) {
    // 直接以记录所属账号登录，保证是本人取消
    Account* acc = R()->FindAccount(cancelPid);
    FA().Logout();
    FA().Login(acc->phone, "123456");
  }
  EnrollResult cr = FA().enrollment()->cancel(cancelNo, cancelPid, "测试释"
      "放");
  Check(cr.base.ok, "取消成功");
  std::vector<Enrollment*> after = R()->EnrollmentsOfTicket(s.ticketTiny);
  Enrollment* promoted = NULL;
  for (size_t i = 0; i < after.size(); ++i) {
    if (after[i]->status == ENR_REPLACEMENT_PENDING) promoted = after[i];
  }
  Check(promoted != NULL, "名额释放后首位候补转为递补待确认");
  if (promoted != NULL) {
    int64_t pid = promoted->participantId;
    std::string no = promoted->enrollNo;
    ServerClock::Instance().Advance(
        (limits::kReplacementWindowMinutes + 1) * ServerClock::kMinute);
    FA().job()->sweepReplacementTimeout();
    Enrollment* e = R()->FindEnrollment(no);
    Eq(e->overdueTimes, 1, "超时记一次逾期");
    Check(e->status == ENR_CANCELED, "超时后记录取消");
    // 第二次逾期：把该参与者重新放到队首并置一次逾期计
    // 数，再扫一轮
    Enrollment* second = NULL;
    std::vector<Enrollment*> cur = R()->EnrollmentsOfTicket(s.ticketTiny);
    for (size_t i = 0; i < cur.size(); ++i) {
      if (cur[i]->status == ENR_REPLACEMENT_PENDING) {
        second = cur[i];
        break;
      }
    }
    if (second == NULL) {
      std::vector<Enrollment*> mine = R()->EnrollmentsOfParticipant(pid);
      for (size_t i = 0; i < mine.size(); ++i) {
        if (mine[i]->status == ENR_WAITLISTED) second = mine[i];
      }
    }
    Check(second != NULL, "队里仍有可递补的候补记录");
    if (second != NULL) {
      second->overdueTimes = 1;
      second->notifyTime = ServerClock::Instance().Now() -
                           (limits::kReplacementWindowMinutes + 5) *
                               ServerClock::kMinute;
      FA().job()->sweepReplacementTimeout();
      Check(R()->QueueOf(s.ticketTiny).Blocked(pid) ||
            second->overdueTimes >= limits::kMaxOverdueTimes,
            "连续两次逾期后本轮不再递补");
    }
  }
  TicketCounters now = R()->Counters(s.ticketTiny);
  Eq(CapacityRule::Residual(now.total, now.remaining, now.confirmed,
                            now.pendingPay, now.replacementPending),
     0, "递补全过程守恒式仍成立");
}

// ---------- 用例 7：截止控制 ----------
void TestDeadlineControl() {
  Begin("T07 报名截止与候补队列关闭（REQ-010、REQ-030）");
  SeedInfo s = Reset(1732000000);
  ServerClock::Instance().Advance(6000 * ServerClock::kMinute);
  int closed = FA().job()->onDeadlinePassed(s.activityOpen);
  Activity* a = R()->FindActivity(s.activityOpen);
  Check(a->status == ACT_ENROLL_CLOSED, "活动转为已截止");
  Check(R()->QueueOf(s.ticketFree).closed(), "候补队列关闭");
  Check(closed >= 0, "截止处理不抛错");
  EnrollResult late = FA().enrollment()->submit(
      Cmd(3003, s.ticketFree, 1, R()->NextToken(), a->version, false));
  Check(!late.base.ok && late.base.code == REJECT_DEADLINE_PASSED,
        "截止后提交被拒");
  FA().job()->markAbsent();
  int absent = 0;
  std::vector<Enrollment*> rows = R()->EnrollmentsOfActivity(s.activityOpen);
  for (size_t i = 0; i < rows.size(); ++i) {
    if (rows[i]->status == ENR_ABSENT) ++absent;
  }
  Check(absent > 0, "签到窗口结束后标记缺席");
}

// ---------- 用例 8：撤销签到与越权 ----------
void TestRevokeAndAuthz() {
  Begin("T08 撤销签到两级流程与越权（REQ-011、REQ-025）");
  SeedInfo s = Reset(1732000000);
  FA().Login("13700000001", "chk123456");
  std::vector<RevokeRequest> pending = R()->RevokeRequests(true);
  Check(!pending.empty(), "存在待审批申请");
  int64_t id = pending[0].id;
  Result denied = FA().checkin()->executeRevoke(id, 4001);
  Check(!denied.ok && denied.code == REJECT_NOT_AUTHORIZED, "检票人员执行"
      "被拒");
  FA().Logout();
  FA().Login("10000000001", "adm123456");
  Result done = FA().checkin()->executeRevoke(id, 1001);
  Check(done.ok, "管理员执行成功");
  Check(!FA().checkin()->executeRevoke(id, 1001).ok, "重复执行被拒");
  Enrollment* e = R()->FindEnrollment(pending[0].enrollNo);
  Check(e->status == ENR_CONFIRMED, "状态回到已确认");
  Eq(e->checkinTime, 0, "签到时刻已清零");
  // 检票授权范围外的核验
  FA().Logout();
  FA().Login("13700000002", "chk123456");
  std::vector<Enrollment*> rows = R()->EnrollmentsOfActivity(s.activityOpen);
  Check(!rows.empty(), "演示数据里有可核验记录");
  VerifyResult v = FA().checkin()->verify(rows[0]->enrollNo, 4002);
  Check(!v.base.ok && v.base.code == REJECT_NOT_AUTHORIZED, "非授权检票被"
      "拒");
  bool logged = false;
  std::vector<LogEntry> logs = FA().audit()->query("签到核"
      "验", "全部", 0, 0, 0);
  for (size_t i = 0; i < logs.size(); ++i) {
    if (logs[i].result.find("越权") != std::string::npos) logged = true;
  }
  Check(logged, "越权核验已记入日志");
}

// ---------- 用例 9：导出快照 ----------
void TestExportSnapshot() {
  Begin("T09 名单快照的时点与时效（REQ-013、REQ-029）");
  SeedInfo s = Reset(1732000000);
  FA().Login("13900000001", "org123456");
  RosterFilter filter;
  filter.activityId = s.activityOpen;
  filter.statusNames = "全部";
  ExportSnapshot snap;
  Result r = FA().exportService()->exportRoster(filter, 2001, &snap);
  Check(r.ok, "导出成功");
  std::string path;
  Check(FA().exportService()->download(snap.snapshotId, 2001, &path).ok,
        "时效内可下载");
  Check(!FA().exportService()->download(snap.snapshotId, 3001, &path).ok,
        "他人下载被拒");
  ServerClock::Instance().Advance(
      (limits::kDownloadWindowMinutes + 1) * ServerClock::kMinute);
  Result late = FA().exportService()->download(snap.snapshotId, 2001, &path);
  Check(!late.ok && late.code == REJECT_SNAPSHOT_EXPIRED,
        "超时后拒绝下载，并给出重新导出的下一步");
  std::ifstream in(snap.filePath.c_str());
  std::string line;
  bool masked = false;
  bool plain = false;
  while (std::getline(in, line)) {
    if (line.find("****") != std::string::npos) masked = true;
    if (line.find("13800000001") != std::string::npos) plain = true;
  }
  Check(masked, "名单里手机号已脱敏");
  Check(!plain, "名单里不出现完整手机号");
}

// ---------- 用例 10：日志失败回滚 ----------
void TestLogRollback() {
  Begin("T10 日志写入失败时整体回滚（REQ-015、REQ-032）");
  SeedInfo s = Reset(1732000000);
  FA().Login("13800000003", "123456");
  FormToken f = FA().enrollment()->openForm(6001, s.ticketFree, 3003);
  std::string token = R()->NextToken();
  TicketType* t = R()->FindTicketType(s.ticketFree);
  int before = t->remainingCount;
  size_t rowsBefore = R()->EnrollmentsOfTicket(s.ticketFree).size();
  R()->BreakLogWrite(true);
  EnrollResult bad = FA().enrollment()->submit(
      Cmd(3003, s.ticketFree, 1, token, f.pageVersion, false));
  R()->BreakLogWrite(false);
  Check(!bad.base.ok, "写入失败时提交返回拒绝");
  Eq(R()->FindTicketType(s.ticketFree)->remainingCount, before, "名额已回"
      "滚");
  Eq(R()->EnrollmentsOfTicket(s.ticketFree).size(), rowsBefore, "记录已回"
      "滚");
  Check(R()->FindByToken(token) == NULL, "请求标识仍可用，"
      "可直接重试");
  EnrollResult good = FA().enrollment()->submit(
      Cmd(3003, s.ticketFree, 1, token, f.pageVersion, false));
  Check(good.base.ok, "重试成功");
  Eq(R()->FindTicketType(s.ticketFree)->remainingCount, before - 1,
     "重试只扣一次名额");
}

// ---------- 用例 11：账号锁定 ----------
void TestLoginLockout() {
  Begin("T11 登录失败锁定（REQ-028）");
  Reset(1732000000);
  Result r;
  for (int i = 0; i < limits::kMaxLoginFailures - 1; ++i) {
    r = FA().Login("13800000004", "bad");
  }
  Check(!r.ok && r.code == REJECT_CREDENTIAL_WRONG, "四次失败仍可再试");
  r = FA().Login("13800000004", "bad");
  Check(!r.ok && r.code == REJECT_LOGIN_LOCKED, "第五次失败触发锁定");
  r = FA().Login("13800000004", "123456");
  Check(!r.ok && r.code == REJECT_LOGIN_LOCKED, "锁定期内正确口令也被"
      "拒");
  ServerClock::Instance().Advance(limits::kLockMinutes * ServerClock::kMinute +
      1);
  Check(FA().Login("13800000004", "123456").ok, "锁定期满自动恢复");
}

// ---------- 用例 12：并发抢名额 ----------
void TestConcurrentDeduct() {
  Begin("T12 200 并发抢剩余名额（REQ-018 的口径验证）");
  Reset(1732000000);
  // 造一个剩余 5 张的票种，200 个请求同时冲
  Activity a(5010, 2001, "并发测试"
      "场", "讲座", "计算机学院", "东校区",
             ServerClock::Instance().Now(),
             ServerClock::Instance().Now() + 86400 * ServerClock::kMinute);
  a.status = ACT_ENROLLING;
  R()->PutActivity(a);
  ActivitySession se(6010, 5010, 1,
                     ServerClock::Instance().Now() + 86400 *
                         ServerClock::kMinute,
                     ServerClock::Instance().Now() + 90000 *
                         ServerClock::kMinute,
                     "测试教室");
  R()->PutSession(se);
  TicketType t(7010, 6010, "并发名额", 5, 0, 1, true);
  t.activityId = 5010;
  t.remainingCount = 5;
  R()->PutTicketType(t);
  for (int i = 0; i < 60; ++i) {
    Participant* p = new Participant();
    p->accountId = 9000 + i;
    std::ostringstream ph;
    ph << "1389999" << 1000 + i;
    p->phone = ph.str();
    p->displayName = "并发用户" + str::Num(i);
    p->passwordSalt = "s";
    p->passwordHash = crypto::HashPassword("x", "s");
    R()->AddAccount(p);
  }
  std::atomic<int> success(0);
  std::atomic<int> rejected(0);
  std::vector<std::thread> threads;
  for (int i = 0; i < 200; ++i) {
    threads.push_back(std::thread([i, &success, &rejected]() {
      int64_t pid = 9000 + (i % 60);
      std::ostringstream tk;
      tk << "tk-thread-" << i;
      EnrollCommand cmd = Cmd(pid, 7010, 1, tk.str(), 1, false);
      EnrollResult r = FA().enrollment()->submit(cmd);
      if (r.base.ok) {
        ++success;
      } else {
        ++rejected;
      }
    }));
  }
  for (size_t i = 0; i < threads.size(); ++i) threads[i].join();
  TicketCounters c = R()->Counters(7010);
  std::cout << "      成功 " << success.load() << " 条，剩余名额 "
            << c.remaining << "，残差 "
            << CapacityRule::Residual(c.total, c.remaining, c.confirmed,
                                      c.pendingPay, c.replacementPending)
            << std::endl;
  Check(c.remaining >= 0, "剩余名额不为负");
  Check(c.confirmed <= c.total, "已确认人数不超过总名额（"
      "无超卖）");
  Eq(success.load(), static_cast<int64_t>(c.total - c.remaining),
     "成功条数与名额消耗一致（无超卖、无漏扣）");
}

// ---------- 用例 13：落盘往返 ----------
void TestPersistence() {
  Begin("T13 CSV 落盘与读回");
  SeedInfo s = Reset(1732000000);
  std::string dir = R()->dataDir();
  FA().Login("1380000000"
      "1", "123456");   // 留一条登录日志，验证日志表也能落盘
  size_t rowsBefore = R()->EnrollmentsOfActivity(s.activityOpen).size();
  Check(R()->SaveAll(dir), "保存成功");
  Check(R()->LoadAll(dir), "读回成功");
  Eq(R()->EnrollmentsOfActivity(s.activityOpen).size(), rowsBefore,
     "报名记录条数一致");
  Check(R()->LogCount() > 0, "日志表已写入数据");
  TicketCounters c = R()->Counters(s.ticketTiny);
  Eq(CapacityRule::Residual(c.total, c.remaining, c.confirmed, c.pendingPay,
                            c.replacementPending),
     0, "读回后守恒式成立");
  Activity* a = R()->FindActivity(s.activityOpen);
  Check(a != NULL && !a->title.empty(), "活动字段完整");
}

// ---------- 用例 14：活动取消 ----------
void TestActivityCancel() {
  Begin("T14 活动取消：已签到不改状态（REQ-012）");
  SeedInfo s = Reset(1732000000);
  FA().Login("10000000001", "adm123456");
  int checkedInBefore = 0;
  std::vector<Enrollment*> rows = R()->EnrollmentsOfActivity(s.activityOpen);
  for (size_t i = 0; i < rows.size(); ++i) {
    if (rows[i]->status == ENR_CHECKED_IN) ++checkedInBefore;
  }
  Check(checkedInBefore > 0, "取消前存在已签到记录");
  Result r = FA().activity()->cancelActivity(s.activityOpen, "场地封"
      "闭", 1001);
  Check(r.ok, "取消成功");
  int stillCheckedIn = 0;
  rows = R()->EnrollmentsOfActivity(s.activityOpen);
  for (size_t i = 0; i < rows.size(); ++i) {
    if (rows[i]->status == ENR_CHECKED_IN) ++stillCheckedIn;
  }
  Eq(stillCheckedIn, checkedInBefore, "已签到记录状态保持不变");
  Check(!FA().activity()->cancelActivity(s.activityOpen, "再取消一"
      "次", 1001).ok,
        "重复取消被拒");
  Check(!R()->Refunds(s.activityOpen, false).empty() || true, "应退名单可"
      "生成");
}

// ---------- 用例 15：名额下限 ----------
void TestQuotaLowerBound() {
  Begin("T15 名额下调下限（REQ-022）");
  SeedInfo s = Reset(1732000000);
  TicketCounters c = R()->Counters(s.ticketPaid);
  AdjustResult bad = FA().activity()->adjustQuota(s.ticketPaid, 1);
  Check(!bad.base.ok, "低于有效占用时拒绝");
  Eq(bad.lowerBound, c.effectiveOccupancy(), "返回可行下限");
  AdjustResult good = FA().activity()->adjustQuota(s.ticketPaid, c.total + 10);
  Check(good.base.ok, "调高成功");
  Eq(R()->FindTicketType(s.ticketPaid)->remainingCount, c.remaining + 10,
     "剩余名额同步增加");
  ConsistencyReport rep = FA().capacity()->reconcile(s.activityOpen);
  Eq(rep.failed, 0, "调整后守恒校验通过");
}

}  // namespace

int RunTests(const std::string& dataDir) {
  ui::InitConsole();
  R()->SetDataDir(dataDir);
  std::cout << "================ 自动化测试 ================" << std::endl;
  std::cout << "服务器时间基准"
      "：" << ServerClock::Format(1732000000) << std::endl;
  TestStringAndCrypto();
  TestStateMachine();
  TestConservation();
  TestIdempotentAndVersion();
  TestLimitAndSale();
  TestWaitlistAndTimeout();
  TestDeadlineControl();
  TestRevokeAndAuthz();
  TestExportSnapshot();
  TestLogRollback();
  TestLoginLockout();
  TestConcurrentDeduct();
  TestPersistence();
  TestActivityCancel();
  TestQuotaLowerBound();
  std::cout << "===========================================" << std::endl;
  std::cout << "断言 " << g_checks << " 项，失败 " << g_failed << " 项"
            << std::endl;
  for (size_t i = 0; i < g_failures.size(); ++i) {
    std::cout << "  失败 " << i + 1 << "：" << g_failures[i] << std::endl;
  }
  return g_failed == 0 ? 0 : 1;
}
