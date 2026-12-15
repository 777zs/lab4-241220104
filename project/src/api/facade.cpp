// 接口层实现。口令一律走 crypto 加盐哈希，明文不落库（REQ-029）。
#include <cstdint>
#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include "common/clock.h"
#include "common/crypto.h"

#include "api/facade.h"

namespace {

const char* kActorAdmin = "管理员";

bool MatchesKeyword(const Activity& a, const std::string& kw) {
  if (kw.empty()) return true;
  std::string lower = str::ToLower(kw);
  return str::Contains(str::ToLower(a.title), lower) ||
         str::Contains(str::ToLower(a.category), lower) ||
         str::Contains(str::ToLower(a.club), lower);
}

bool MatchesStatus(const std::string& filter, ActivityStatus s) {
  if (filter.empty() || filter == "全部") return true;
  std::vector<std::string> names = str::Split(filter, ',');
  std::string want = ActivityStatusName(s);
  for (size_t i = 0; i < names.size(); ++i) {
    if (str::Trim(names[i]) == want) return true;
  }
  return false;
}

}  // namespace

Facade::Facade() : app_(AppContext::Instance()) {}

Facade& Facade::Instance() {
  static Facade facade;
  return facade;
}

Result Facade::Register(const std::string& phone, const std::string& name,
                       const std::string& password, Role role) {
  if (!str::IsValidPhone(phone)) {
    return RejectCatalog::Of(REJECT_PHONE_INVALID);
  }
  if (str::Trim(name).empty()) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "姓名不能为空");
  }
  if (password.size() < 6) {
    return RejectCatalog::Of(REJECT_FIELD_INVALID, "密码至少 6 位");
  }
  if (repo()->FindByPhone(phone) != NULL) {
    return RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT, "该手机号已注册");
  }
  Account* a = NULL;
  if (role == ROLE_ORGANIZER) {
    Organizer* o = new Organizer();
    o->qualification = QUAL_NOT_SUBMITTED;
    a = o;
  } else if (role == ROLE_TICKET_CHECKER) {
    a = new TicketChecker();
  } else if (role == ROLE_ADMIN) {
    a = new Admin();
  } else {
    a = new Participant();
  }
  a->accountId = repo()->NextId("account");
  a->phone = phone;
  a->displayName = str::Trim(name);
  a->role = role;
  a->passwordSalt = crypto::MakeSalt();
  a->passwordHash = crypto::HashPassword(password, a->passwordSalt);
  if (!repo()->AddAccount(a)) {
    delete a;   // 入库失败时释放，避免泄漏
    return RejectCatalog::Of(REJECT_DUPLICATE_SUBMIT, "该手机号已注册");
  }
  audit()->append(LogEntry(LOG_REGISTER, a->accountId, a->phone, "成功",
                           RoleName(role)));
  Result r = Result::Success("注册成功，"
      "角色为" + std::string(RoleName(role)),
                            str::Num(a->accountId));
  r.nextStep = std::string(role == ROLE_ORGANIZER
                               ? "组织者须先提交资质审核才能创建"
                                   "活动"
                               : "可直接登录使用");
  return r;
}

Result Facade::Login(const std::string& phone, const std::string& password) {
  int64_t now = ServerClock::Instance().Now();
  Account* a = repo()->FindByPhone(phone);
  if (a == NULL) {
    audit()->append(LogEntry(LOG_LOGIN, 0, phone, "失败", "账号不存在"));
    return RejectCatalog::Of(REJECT_CREDENTIAL_WRONG);
  }
  if (!a->enabled) {
    return RejectCatalog::Of(REJECT_NOT_AUTHORIZED, "账号已停用");
  }
  if (a->IsLocked(now)) {
    Result r = RejectCatalog::Of(REJECT_LOGIN_LOCKED);
    r.nextStep = "请等待 " + str::Num(a->LockRemainingMinutes(now)) +
                 " 分钟后重试，或请管理员在界面7 解锁";
    audit()->append(LogEntry(LOG_LOGIN, a->accountId, phone, "拒绝（"
        "锁定）", ""));
    return r;
  }
  if (!a->verifyPassword(password)) {
    bool locked = a->OnLoginFailed();
    audit()->append(LogEntry(LOG_LOGIN, a->accountId, phone, "失败",
                             locked ? "第五次失败，"
                                 "账号锁定" : "口令不匹配"));
    if (locked) {
      Result r = RejectCatalog::Of(REJECT_LOGIN_LOCKED);
      r.nextStep = "连续失败 " + str::Num(limits::kMaxLoginFailures) +
                   " 次已锁定 " + str::Num(limits::kLockMinutes) + " "
                       "分钟";
      return r;
    }
    int left = limits::kMaxLoginFailures - a->failedAttempts;
    Result r = RejectCatalog::Of(REJECT_CREDENTIAL_WRONG);
    r.nextStep = "再失败 " + str::Num(left) + " 次账号将被临时锁定";
    return r;
  }
  a->OnLoginSucceeded();
  session_.accountId = a->accountId;
  session_.name = a->displayName;
  session_.phone = a->phone;
  session_.role = a->role;
  session_.signedIn = true;
  session_.loginTime = now;
  audit()->append(LogEntry(LOG_LOGIN, a->accountId, phone, "成功",
                           RoleName(a->role)));
  Result r = Result::Success("欢迎，" + a->displayName + "（" +
                                 std::string(RoleName(a->role)) + "）",
                             str::Num(a->accountId));
  r.nextStep = "主菜单按角色显示可用功能";
  return r;
}

Result Facade::Logout() {
  if (!session_.signedIn) return Result::Success("当前未登录");
  audit()->append(LogEntry(LOG_LOGIN, session_.accountId, session_.phone, "登"
      "出",
                           ""));
  session_ = SessionInfo();
  return Result::Success("已退出登录");
}

void Facade::UnlockAccount(const std::string& phone, int64_t operatorId) {
  Account* a = repo()->FindByPhone(phone);
  if (a == NULL) return;
  a->Unlock();
  audit()->append(LogEntry(LOG_LOGIN, operatorId, phone,
                           std::string(kActorAdmin) + "解锁", ""));
}

std::string Facade::RoleText() const {
  return RoleName(session_.role);
}

std::string Facade::WhoText() const {
  if (!session_.signedIn) return "未登录";
  return session_.name + "/" + RoleName(session_.role);
}

std::vector<ActivityCard> Facade::BrowseActivities(
    const std::string& keyword, const std::string& campus,
    const std::string& statusFilter) {
  std::vector<ActivityCard> out;
  std::vector<Activity*> all = repo()->Activities();
  for (size_t i = 0; i < all.size(); ++i) {
    Activity* a = all[i];
    if (!MatchesKeyword(*a, keyword)) continue;
    if (!campus.empty() && campus != "全部" && a->campus != campus) continue;
    if (!MatchesStatus(statusFilter, a->status)) continue;
    if (a->status == ACT_DRAFT || a->status == ACT_PENDING_REVIEW) {
      // 草稿与待审核只对自己和管理员可见（REQ-004）
      if (!session_.signedIn ||
          (session_.accountId != a->organizerId && session_.role !=
              ROLE_ADMIN)) {
        continue;
      }
    }
    out.push_back(CardOf(a->activityId));
  }
  std::sort(out.begin(), out.end(),
            [](const ActivityCard& x, const ActivityCard& y) {
              return x.activityId < y.activityId;
            });
  return out;
}

ActivityCard Facade::CardOf(int64_t activityId) {
  ActivityCard c;
  c.activityId = activityId;
  c.sessions = 0;
  c.pageVersion = 0;
  Activity* a = repo()->FindActivity(activityId);
  if (a == NULL) return c;
  c.title = a->title;
  c.category = a->category;
  c.club = a->club;
  c.campus = a->campus;
  c.statusText = ActivityStatusName(a->status);
  c.enrollWindow = ServerClock::Format(a->enrollStartTime) + " ~ " +
                   ServerClock::Format(a->enrollEndTime);
  c.pageVersion = a->version;
  int64_t now = ServerClock::Instance().Now();
  c.deadlineText = now < a->enrollEndTime
                       ? "剩余 " + str::Num((a->enrollEndTime - now) /
                                           ServerClock::kMinute) + " 分钟"
                       : "已截止";
  std::vector<ActivitySession> sessions = repo()->SessionsOf(activityId);
  c.sessions = static_cast<int>(sessions.size());
  for (size_t i = 0; i < sessions.size(); ++i) {
    std::ostringstream head;
    head << "场次" << sessions[i].seqNo << " "
         << ServerClock::Format(sessions[i].beginTime) << " "
         << sessions[i].venue;
    c.ticketLines.push_back(head.str());
    std::vector<TicketType> tickets =
        repo()->TicketTypesOfSession(sessions[i].sessionId);
    for (size_t j = 0; j < tickets.size(); ++j) {
      c.ticketLines.push_back("    " + DescribeTicket(tickets[j]));
    }
  }
  return c;
}

std::string Facade::DescribeTicket(const TicketType& t) const {
  std::ostringstream os;
  os << t.name << "  剩余 " << t.remainingCount << "/" << t.totalCount
     << "  " << (t.freeTicket ? "免费" : str::Yuan(t.price))
     << "  限购 " << t.perUserLimit << " 张";
  if (t.stopped) os << "  [已停售]";
  return os.str();
}

std::string Facade::PhoneOf(const Enrollment& e, PhoneView view) const {
  // 本人看自己给全号，名单与检票端一律脱敏（REQ-029）
  if (view == VIEW_SELF && e.participantId == session_.accountId) {
    return e.participantPhone;
  }
  return str::MaskPhone(e.participantPhone);
}

std::string Facade::DeadlineCountdown(int64_t activityId) {
  Activity* a = repo()->FindActivity(activityId);
  if (a == NULL) return "";
  return ServerClock::Instance().RemainingText(a->enrollEndTime);
}

std::string Facade::ReplacementCountdown(const Enrollment& e) {
  if (e.status != ENR_REPLACEMENT_PENDING) return "";
  int64_t end = e.notifyTime +
                  limits::kReplacementWindowMinutes * ServerClock::kMinute;
  // 倒计时按服务器时间算，界面本地时间不参与判定（REQ-021）
  return "确认剩余 " + ServerClock::Instance().RemainingText(end);
}

EnrollmentRow Facade::RowOf(const Enrollment& e, PhoneView view) {
  EnrollmentRow r;
  r.enrollNo = e.enrollNo;
  Activity* a = repo()->FindActivity(e.activityId);
  r.activityTitle = a == NULL ? "" : a->title;
  TicketType* t = repo()->FindTicketType(e.ticketTypeId);
  r.ticketName = t == NULL ? "" : t->name;
  r.statusText = EnrollmentStatusName(e.status);
  r.name = e.participantName;
  r.phoneDisplay = PhoneOf(e, view);
  r.submitText = ServerClock::FormatDate(e.submitTime);
  r.amountText = e.paidAmount > 0 ? str::Yuan(e.paidAmount)
                                  : (t != NULL && !t->freeTicket
                                         ? str::Yuan(t->price * e.quantity)
                                         : "0.00");
  WaitlistQueue& q = repo()->QueueOf(e.ticketTypeId);
  if (e.status == ENR_WAITLISTED) {
    r.extra = "候补第 " + str::Num(q.PositionOf(e.enrollNo)) + " 位";
  } else if (e.status == ENR_REPLACEMENT_PENDING) {
    r.extra = ReplacementCountdown(e);
  } else if (e.status == ENR_CHECKED_IN) {
    r.extra = "签到 " + ServerClock::Format(e.checkinTime);
  } else if (e.status == ENR_CANCELED && !e.cancelReason.empty()) {
    r.extra = e.cancelReason;
  }
  return r;
}

int Facade::UnreadNotices() {
  if (!session_.signedIn) return 0;
  return static_cast<int>(repo()->NoticesOf(session_.accountId, true).size());
}

std::vector<Notice*> Facade::Notices(bool unreadOnly) {
  if (!session_.signedIn) return std::vector<Notice*>();
  return repo()->NoticesOf(session_.accountId, unreadOnly);
}

void Facade::ReadNotice(int64_t noticeId) {
  repo()->MarkNoticeRead(noticeId);
}
