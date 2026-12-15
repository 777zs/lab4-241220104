// 演示数据的具体内容。号码与人名都是课堂演示用的假数
// 据。
// 名额数与报名记录是配平写的：每张票种都满足 REQ-027 的
// 守恒式，
// 这样对账功能一上来就能给出"通过"，异常要靠操作制造，
// 而不是数据本身带病。
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "common/crypto.h"
#include "infra/seed.h"
#include "infra/store.h"

namespace {

Account* MakeAccount(Repository* repo, int64_t id, const std::string& phone,
                     const std::string& name, Role role,
                     const std::string& password) {
  Account* a = NULL;
  if (role == ROLE_ORGANIZER) {
    Organizer* o = new Organizer();
    o->club = "计算机学院";
    o->qualification = QUAL_APPROVED;
    a = o;
  } else if (role == ROLE_TICKET_CHECKER) {
    a = new TicketChecker();
  } else if (role == ROLE_ADMIN) {
    a = new Admin();
  } else {
    a = new Participant();
  }
  a->accountId = id;
  a->phone = phone;
  a->displayName = name;
  a->role = role;
  a->passwordSalt = crypto::MakeSalt();
  a->passwordHash = crypto::HashPassword(password, a->passwordSalt);
  repo->AddAccount(a);
  return a;
}

// 直接写记录的场景：初始数据要能精确配平名额，故不走
// 服务层
void AddEnrollment(Repository* repo, int64_t activityId, int64_t sessionId,
                   int64_t ticketTypeId, Account* who, int qty,
                   EnrollmentStatus status, int64_t price, int seq) {
  (void)seq;   // 编号统一由仓储发号，seq
      // 仅用于演示数据的书写顺序
  Enrollment e;
  e.enrollNo = repo->NextEnrollNo();
  e.activityId = activityId;
  e.sessionId = sessionId;
  e.ticketTypeId = ticketTypeId;
  e.participantId = who->accountId;
  e.participantName = who->displayName;
  e.participantPhone = who->phone;
  e.quantity = qty;
  e.status = status;
  e.paidAmount = (status == ENR_CONFIRMED || status == ENR_CHECKED_IN ||
                  status == ENR_PENDING_PAYMENT)
                     ? price * qty
                     : 0;
  e.requestToken = repo->NextToken();
  e.pageVersion = 1;
  e.submitTime = ServerClock::Instance().Now() - 6 * ServerClock::kHour;
  e.entryCode = str::MakeEntryCode(e.enrollNo);
  if (status == ENR_CHECKED_IN) {
    e.checkinTime = ServerClock::Instance().Now() - ServerClock::kHour;
    e.checkinOperatorId = 4001;
  }
  if (status == ENR_CANCELED) {
    e.cancelTime = ServerClock::Instance().Now() - ServerClock::kHour;
    e.cancelReason = "本人取消";
  }
  repo->InsertEnrollment(e);
}

}  // namespace

SeedInfo LoadSeedData(Repository* repo) {
  SeedInfo info;
  repo->ClearAll();

  // 账号：十一名参与者、两名组织者、两名检票人员、一名
  // 管理员
  Account* p1 = MakeAccount(repo, 3001, "13800000001", "张士博",
                            ROLE_PARTICIPANT, "123456");
  Account* p2 = MakeAccount(repo, 3002, "13800000002", "李明",
                            ROLE_PARTICIPANT, "123456");
  Account* p3 = MakeAccount(repo, 3003, "13800000003", "王芳",
                            ROLE_PARTICIPANT, "123456");
  Account* p4 = MakeAccount(repo, 3004, "13800000004", "赵磊",
                            ROLE_PARTICIPANT, "123456");
  Account* p5 = MakeAccount(repo, 3005, "13800000005", "陈静",
                            ROLE_PARTICIPANT, "123456");
  const char* crowdNames[6] = {"观众甲", "观众乙", "观众丙",
                               "观众丁", "观众戊", "观众己"};
  Account* crowd[6];
  for (int i = 0; i < 6; ++i) {
    std::ostringstream ph;
    ph << "1380000010" << i;
    crowd[i] = MakeAccount(repo, 3006 + i, ph.str(), crowdNames[i],
                           ROLE_PARTICIPANT, "123456");
  }
  Account* o1 = MakeAccount(repo, 2001, "13900000001", "白铭洋",
                            ROLE_ORGANIZER, "org123456");
  Account* org2 = MakeAccount(repo, 2002, "13900000002", "周涛",
                              ROLE_ORGANIZER, "org123456");
  static_cast<Organizer*>(org2)->qualification = QUAL_PENDING;
  Account* c1 = MakeAccount(repo, 4001, "13700000001", "孙悦",
                            ROLE_TICKET_CHECKER, "chk123456");
  MakeAccount(repo, 4002, "13700000002", "洪波", ROLE_TICKET_CHECKER,
              "chk123456");
  MakeAccount(repo, 1001, "10000000001", "管理员", ROLE_ADMIN, "adm123456");
  info.accounts = 16;

  int64_t now = ServerClock::Instance().Now();

  // 活动一：报名中，免费票 100 张（占 8）、收费票 30 张（
  // 待支付 3）
  Activity a1(5001, o1->accountId, "AI 系列讲座："
      "大模型应用实践", "讲座",
              "计算机学院", "东校"
                  "区", now, now + 1440 * ServerClock::kMinute);
  a1.intro = "第三讲：从需求到实现的工程化路径";
  a1.status = ACT_ENROLLING;
  repo->PutActivity(a1);
  ActivitySession s1(6001, 5001, 1, now + 3 * ServerClock::kDay,
                     now + 3 * ServerClock::kDay + 2 * ServerClock::kHour,
                     "主楼报告厅");
  repo->PutSession(s1);
  TicketType tf(7001, 6001, "普通席（免费）", 100, 0, 1, true);
  tf.activityId = 5001;
  tf.remainingCount = 93;
  repo->PutTicketType(tf);
  TicketType tp(7002, 6001, "研讨席（收费）", 30, 3900, 2, false);
  tp.activityId = 5001;
  tp.remainingCount = 27;
  repo->PutTicketType(tp);
  info.activityOpen = 5001;
  info.ticketFree = 7001;
  info.ticketPaid = 7002;

  // 活动二：名额只有 5 个且已售罄，用来演示名额已满、候
  // 补与递补
  Activity a2(5002, o1->accountId, "校园马拉松报"
      "名", "体育", "体育部", "南校区",
              now, now + 2880 * ServerClock::kMinute);
  a2.intro = "5 公里健身跑，按报名顺序发放号码布";
  a2.status = ACT_ENROLLING;
  repo->PutActivity(a2);
  ActivitySession s2(6002, 5002, 1, now + 7 * ServerClock::kDay,
                     now + 7 * ServerClock::kDay + 4 * ServerClock::kHour,
                     "南校区体育场");
  repo->PutSession(s2);
  TicketType tt(7003, 6002, "参赛名额", 5, 2500, 1, false);
  tt.activityId = 5002;
  tt.remainingCount = 0;
  repo->PutTicketType(tt);
  info.activityTiny = 5002;
  info.ticketTiny = 7003;

  // 活动三：待审核；活动四：草稿
  Activity a3(5003, org2->accountId, "程序设计竞赛集"
      "训", "竞赛", "ACM 协会",
              "北校区", now + ServerClock::kDay, now + 2 *
                  ServerClock::kDay);
  a3.status = ACT_PENDING_REVIEW;
  repo->PutActivity(a3);
  ActivitySession s3(6003, 5003, 1, now + 10 * ServerClock::kDay,
                     now + 10 * ServerClock::kDay + 6 * ServerClock::kHour,
                     "北校区机房");
  repo->PutSession(s3);
  TicketType t3(7004, 6003, "集训席位", 40, 0, 1, true);
  t3.activityId = 5003;
  repo->PutTicketType(t3);
  info.activityReview = 5003;

  Activity a4(5004, o1->accountId, "社团纳新宣讲"
      "会", "社团活动", "社团联合会",
              "东校区", now + 5 * ServerClock::kDay, now + 6 *
                  ServerClock::kDay);
  a4.status = ACT_DRAFT;
  repo->PutActivity(a4);
  info.activityDraft = 5004;

  info.activities = 4;
  info.sessions = 4;
  info.ticketTypes = 4;

  int seq = 0;
  // 普通席占 8 个名额：1 条已签到 + 6 条已确认，另有 1 条
  // 已取消不占名额
  AddEnrollment(repo, 5001, 6001, 7001, p1, 1, ENR_CHECKED_IN, 0, ++seq);
  AddEnrollment(repo, 5001, 6001, 7001, p2, 1, ENR_CONFIRMED, 0, ++seq);
  for (int i = 0; i < 5; ++i) {
    AddEnrollment(repo, 5001, 6001, 7001, crowd[i], 1, ENR_CONFIRMED, 0, ++seq);
  }
  AddEnrollment(repo, 5001, 6001, 7001, crowd[5], 1, ENR_CANCELED, 0, ++seq);
  // 研讨席 3 条待支付：收费票提交后先到待支付，组织者线
  // 下确认收款再转已确认
  AddEnrollment(repo, 5001, 6001, 7002, p3, 1, ENR_PENDING_PAYMENT, 3900,
      ++seq);
  AddEnrollment(repo, 5001, 6001, 7002, p4, 1, ENR_PENDING_PAYMENT, 3900,
      ++seq);
  AddEnrollment(repo, 5001, 6001, 7002, p5, 1, ENR_PENDING_PAYMENT, 3900,
      ++seq);
  // 参赛名额 5 条已确认，队里再排 3 条候补
  Account* five[5] = {p1, p2, p3, p4, p5};
  for (int i = 0; i < 5; ++i) {
    AddEnrollment(repo, 5002, 6002, 7003, five[i], 1, ENR_CONFIRMED, 2500,
                  ++seq);
  }
  WaitlistQueue& q = repo->QueueOf(7003);
  // 候补队列排观众丁、戊、己，把 3006/3007 留给演示时的新
  // 请求
  for (int i = 0; i < 3; ++i) {
    Enrollment e;
    e.enrollNo = repo->NextEnrollNo();
    e.activityId = 5002;
    e.sessionId = 6002;
    e.ticketTypeId = 7003;
    e.participantId = crowd[3 + i]->accountId;
    e.participantName = crowd[3 + i]->displayName;
    e.participantPhone = crowd[3 + i]->phone;
    e.quantity = 1;
    e.status = ENR_WAITLISTED;
    e.requestToken = repo->NextToken();
    e.pageVersion = 1;
    e.submitTime = now - 2 * ServerClock::kHour;
    e.entryCode = str::MakeEntryCode(e.enrollNo);
    q.enqueue(&e);
    repo->InsertEnrollment(e);
    ++seq;
  }
  info.enrollments = seq;

  // 检票授权：孙悦负责活动一，洪波未获授权（用于越权核
  // 验演示）
  static_cast<TicketChecker*>(c1)->authorizedActivityId = 5001;

  // 一条已签到记录配一条待审批的撤销申请，界面8 一进去
  // 就有内容
  SeedCheckedInEnrollment(repo, 5001, "现场补录", "13800000201");
  return info;
}

std::string SeedCheckedInEnrollment(Repository* repo, int64_t activityId,
                                   const std::string& name,
                                   const std::string& phone) {
  std::vector<TicketType> tickets = repo->TicketTypesOfActivity(activityId);
  if (tickets.empty()) return "";
  // 名额同步扣减一个，保证这份数据本身也满足守恒式
  TicketType* t = repo->FindTicketType(tickets[0].ticketTypeId);
  if (t->remainingCount > 0) --t->remainingCount;
  repo->PutTicketType(*t);

  Enrollment e;
  e.enrollNo = repo->NextEnrollNo();
  e.activityId = activityId;
  e.sessionId = t->sessionId;
  e.ticketTypeId = t->ticketTypeId;
  e.participantId = 3005;
  e.participantName = name;
  e.participantPhone = phone;
  e.quantity = 1;
  e.status = ENR_CHECKED_IN;
  e.paidAmount = t->freeTicket ? 0 : t->price;
  e.requestToken = repo->NextToken();
  e.pageVersion = t->version;
  e.submitTime = ServerClock::Instance().Now() - 3 * ServerClock::kHour;
  e.checkinTime = ServerClock::Instance().Now() - 30 * ServerClock::kMinute;
  e.checkinOperatorId = 4001;
  e.entryCode = str::MakeEntryCode(e.enrollNo);
  repo->InsertEnrollment(e);

  RevokeRequest r;
  r.id = repo->NextId("revoke_request");
  r.enrollNo = e.enrollNo;
  r.activityId = activityId;
  r.applicantId = 4001;
  r.reason = "误签：同一人重复核验";
  r.applyTime = ServerClock::Instance().Now() - 20 * ServerClock::kMinute;
  r.executed = false;
  repo->PutRevokeRequest(r);
  return e.enrollNo;
}
