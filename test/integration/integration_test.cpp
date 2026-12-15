// 集成测试：自顶向下串联八个模块，走一条完整业务链。
// 覆盖：仓储与 CSV 持久化、种子数据、报名服务、名额服务、签到服务、
//       导出服务、活动管理服务、审计日志服务。
// 用法：integration_test            （全部步骤）
//       integration_test --verbose  （打印每步细节）
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "api/facade.h"
#include "common/clock.h"
#include "common/common.h"
#include "infra/seed.h"
#include "infra/store.h"

namespace {

int g_steps = 0;
int g_failed = 0;

void Step(const std::string& name) {
  ++g_steps;
  std::cout << "[" << g_steps << "] " << name << std::endl;
}

void Expect(bool cond, const std::string& what) {
  if (cond) {
    std::cout << "    通过：" << what << std::endl;
    return;
  }
  ++g_failed;
  std::cout << "    失败：" << what << std::endl;
}

Facade& FA() { return Facade::Instance(); }
Repository* R() { return FA().repo(); }

// 演示数据的时间基准与 main.cpp 的 --test 一致
const int64_t kBase = 1732000000;

void Reset() {
  ServerClock::Instance().SetNow(kBase);
  FA().Logout();
  FA().repo()->BreakLogWrite(false);
  LoadSeedData(FA().repo());
}

EnrollCommand MakeCmd(int64_t pid, int64_t tid, int qty,
                      const std::string& token, int version) {
  EnrollCommand cmd;
  TicketType* t = R()->FindTicketType(tid);
  cmd.participantId = pid;
  cmd.ticketTypeId = tid;
  cmd.sessionId = t == NULL ? 0 : t->sessionId;
  cmd.quantity = qty;
  cmd.name = "张士博";
  cmd.phone = "13800000003";
  cmd.requestToken = token;
  cmd.pageVersion = version;
  return cmd;
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  Reset();
  std::cout << "================ 集成测试：报名到核验的完整链路 ================"
            << std::endl;

  // ---- 模块1 仓储 + 种子数据 ----
  Step("仓储与种子数据：活动、场次、票种、账号均可查到");
  Expect(R()->FindActivity(5001) != NULL, "活动 5001 存在");
  Expect(R()->FindTicketType(7002) != NULL, "票种 7002 存在");
  Expect(R()->FindAccount(3011) != NULL, "观众己账号存在");

  // ---- 模块2 活动管理服务：草稿、送审、审批 ----
  Step("活动管理服务：建草稿 → 送审 → 管理员审核通过");
  Expect(FA().Login("13900000001", "org123456").ok, "组织者登录");
  Activity draft;
  draft.activityId = 0;
  draft.organizerId = 2001;
  draft.title = "集成测试活动";
  draft.category = "讲座";
  draft.club = "摄影社";
  draft.campus = "仙林";
  draft.enrollStartTime = kBase;
  draft.enrollEndTime = kBase + 86400;
  draft.status = ACT_DRAFT;
  Result saved = FA().activity()->saveDraft(&draft);
  Expect(saved.ok, "保存草稿：" + saved.message);
  int64_t newId = 0;
  str::ParseLong(saved.refId, &newId);
  Expect(newId > 0, "草稿编号 " + saved.refId);
  Result reviewed = FA().activity()->submitForReview(newId);
  Expect(reviewed.ok, "提交审核：" + reviewed.message);
  Expect(R()->FindActivity(newId) != NULL &&
             R()->FindActivity(newId)->status == ACT_PENDING_REVIEW,
         "状态转为待审核");
  Expect(FA().Login("10000000001", "adm123456").ok, "管理员登录");
  Expect(FA().activity()->review(newId, true, "", 1001).ok, "审核通过");
  Expect(R()->FindActivity(newId) != NULL &&
             R()->FindActivity(newId)->status == ACT_ENROLLING,
         "状态转为报名中");

  // ---- 模块3 名额服务：调整名额并保持守恒 ----
  Step("名额服务：把票种 7002 名额从 30 调到 40");
  int remainingBefore = R()->FindTicketType(7002)->remainingCount;
  Expect(FA().activity()->adjustQuota(7002, 40).base.ok, "名额调整为 40");
  Expect(R()->FindTicketType(7002)->remainingCount ==
             remainingBefore + 10,
         "剩余名额同步增加 10");

  // ---- 模块4 报名服务：提交报名并扣减名额 ----
  Step("报名服务：参与者提交 1 张 7001 免费票");
  Expect(FA().Login("13800000003", "123456").ok, "参与者登录");
  FormToken token = FA().enrollment()->openForm(6001, 7001, 3003);
  Expect(token.valid, "取得表单令牌");
  int remaining2 = R()->FindTicketType(7001)->remainingCount;
  EnrollResult sub = FA().enrollment()->submit(
      MakeCmd(3003, 7001, 1, token.requestToken, token.pageVersion));
  Expect(sub.base.ok, "报名提交成功：" + sub.base.message);
  Expect(R()->FindTicketType(7001)->remainingCount == remaining2 - 1,
         "剩余名额减 1");
  std::string enrollNo = sub.enrollNo;

  // ---- 模块5 名额服务：守恒对账 ----
  Step("名额服务：对活动 5001 做守恒对账");
  ConsistencyReport rep = FA().capacity()->reconcile(5001);
  {
    std::ostringstream os;
    os << "核对 " << rep.checked << " 项，失败 " << rep.failed << " 项";
    Expect(rep.failed == 0, os.str());
  }

  // ---- 模块6 签到服务：核验入场码 ----
  Step("签到服务：检票人员按报名编号核验并签到");
  Expect(FA().Login("13700000001", "chk123456").ok, "检票人员登录");
  VerifyResult vr = FA().checkin()->verify(enrollNo, 4001);
  Expect(vr.base.ok, "核验命中：" + vr.base.message);
  Expect(vr.status == ENR_CONFIRMED, "核验时状态为已确认");
  Expect(R()->FindEnrollment(enrollNo)->status == ENR_CHECKED_IN,
         "签到后状态为已签到");

  // ---- 模块7 导出服务：生成名单快照并下载 ----
  Step("导出服务：组织者导出名单快照并取回文件");
  Expect(FA().Login("13900000001", "org123456").ok, "组织者重新登录");
  RosterFilter filter;
  filter.activityId = 5001;
  filter.statusNames = "全部";
  ExportSnapshot snap;
  Result exported = FA().exportService()->exportRoster(filter, 2001, &snap);
  Expect(exported.ok, "导出成功，快照号 " + snap.snapshotId);
  std::string path;
  Expect(FA().exportService()->download(snap.snapshotId, 2001, &path).ok,
         "下载成功");
  {
    std::ifstream in(path.c_str());
    std::string line;
    int rows = 0;
    while (std::getline(in, line)) ++rows;
    std::ostringstream os;
    os << "快照文件 " << path << " 共 " << rows << " 行";
    Expect(rows >= 2, os.str());
  }

  // ---- 模块8 活动管理 + 审计日志：取消活动不改已签到记录 ----
  Step("活动管理服务：取消活动，已签到记录状态不变（REQ-012）");
  Expect(FA().activity()->cancelActivity(5001, "场地突发状况", 2001).ok,
         "活动取消成功");
  Expect(R()->FindEnrollment(enrollNo)->status == ENR_CHECKED_IN,
         "已签到报名记录保持已签到");
  std::vector<LogEntry> logs =
      FA().audit()->query(std::string(LogTypeName(LOG_CHECKIN)), "", 0, 0,
                                   kBase + 86400);
  {
    std::ostringstream os;
    os << "签到类日志 " << logs.size() << " 条";
    Expect(!logs.empty(), os.str());
  }

  // ---- 模块1 回环：落盘后重新读回 ----
  Step("仓储持久化：SaveAll 后 LoadAll，记录数一致");
  const std::string dir = "/tmp/lab4_integration_data";
  std::system(("mkdir -p " + dir).c_str());
  Expect(R()->SaveAll(dir), "保存到 " + dir);
  size_t before = R()->AllEnrollments().size();
  Expect(R()->LoadAll(dir), "从 " + dir + " 读回");
  size_t after = R()->AllEnrollments().size();
  {
    std::ostringstream os;
    os << "读回前后报名记录数 " << before << " / " << after;
    Expect(before == after && before > 0, os.str());
  }

  std::cout << "================================================================"
            << std::endl;
  std::cout << "集成测试步骤 " << g_steps << " 组，失败 " << g_failed << " 项"
            << std::endl;
  return g_failed == 0 ? 0 : 1;
}