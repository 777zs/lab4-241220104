// M12 公共契约的实现：枚举名称、拒绝原因目录、字符串工
// 具。
#include "common/common.h"

#include <cinttypes>
#include <cstdint>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace {

// 把字节串按 UTF-8 解码出一个码点宽度，中文算 2，其他算 1
// 。
size_t CodePointWidth(unsigned char lead, size_t extra) {
  if (lead < 0x80) return 1;
  if (extra >= 2) return 2;
  return 1;
}

}  // namespace

const char* RoleName(Role role) {
  switch (role) {
    case ROLE_PARTICIPANT: return "参与者";
    case ROLE_ORGANIZER: return "组织者";
    case ROLE_TICKET_CHECKER: return "检票人员";
    case ROLE_ADMIN: return "管理员";
  }
  return "未知角色";
}

const char* ActivityStatusName(ActivityStatus status) {
  switch (status) {
    case ACT_DRAFT: return "草稿";
    case ACT_PENDING_REVIEW: return "待审核";
    case ACT_PUBLISHED: return "已发布";
    case ACT_ENROLLING: return "报名中";
    case ACT_ENROLL_CLOSED: return "已截止";
    case ACT_FINISHED: return "已结束";
    case ACT_CANCELED: return "已取消";
  }
  return "未知状态";
}

const char* EnrollmentStatusName(EnrollmentStatus status) {
  switch (status) {
    case ENR_PENDING_PAYMENT: return "待支付";
    case ENR_CONFIRMED: return "已确认";
    case ENR_WAITLISTED: return "候补中";
    case ENR_REPLACEMENT_PENDING: return "递补待确认";
    case ENR_CHECKED_IN: return "已签到";
    case ENR_ABSENT: return "已缺席";
    case ENR_CANCELED: return "已取消";
    case ENR_REFUNDED: return "已退款";
    case ENR_WAITLIST_CLOSED: return "候补已结束";
  }
  return "未知状态";
}

const char* QualificationStatusName(QualificationStatus status) {
  switch (status) {
    case QUAL_NOT_SUBMITTED: return "待提交";
    case QUAL_PENDING: return "待审核";
    case QUAL_APPROVED: return "已通过";
    case QUAL_REJECTED: return "已驳回";
  }
  return "未知资质状态";
}

const char* ReviewResultName(ReviewResult result) {
  return result == REVIEW_APPROVED ? "通过" : "驳回";
}

const char* NoticeTypeName(NoticeType type) {
  switch (type) {
    case NOTICE_REPLACEMENT: return "递补";
    case NOTICE_KEY_CHANGE: return "关键信息变更";
    case NOTICE_DEADLINE_EXT: return "延长报名";
    case NOTICE_ACTIVITY_CANCELED: return "活动取消";
    case NOTICE_REVIEW_RESULT: return "审核结果";
  }
  return "通知";
}

const char* LogTypeName(LogType type) {
  switch (type) {
    case LOG_LOGIN: return "登录";
    case LOG_REGISTER: return "注册";
    case LOG_ACCOUNT_UNLOCK: return "账号解锁";
    case LOG_ACTIVITY_CREATE: return "活动创建与变更";
    case LOG_ACTIVITY_REVIEW: return "活动审核";
    case LOG_QUOTA_ADJUST: return "名额调整";
    case LOG_ENROLL_SUBMIT: return "报名提交";
    case LOG_ENROLL_CANCEL: return "取消报名";
    case LOG_REPLACEMENT_CONFIRM: return "递补确认";
    case LOG_PAYMENT_MARK: return "收款与退款标记";
    case LOG_CHECKIN: return "签到核验";
    case LOG_CHECKIN_REVOKE: return "撤销签到";
    case LOG_ROSTER_EXPORT: return "名单导出";
  }
  return "其他";
}

Result Result::Success(const std::string& text, const std::string& id) {
  Result r;
  r.ok = true;
  r.message = text;
  r.refId = id;
  return r;
}

Result Result::Fail(RejectCode code, const std::string& reason,
                    const std::string& next) {
  Result r;
  r.ok = false;
  r.code = code;
  r.message = reason;
  r.nextStep = next;
  return r;
}

namespace RejectCatalog {

// 目录本身即 REQ-033 的落地：八类场景各有固定文案，
// 一律"原因＋下一步"两段，不在调用点现写，防止同一个拒
// 绝在不同界面说法不同。
struct Entry {
  RejectCode code;
  const char* reason;
  const char* next;
};

const Entry kTable[] = {
  {REJECT_QUOTA_FULL, "该票种名额已满",
   "可加入候补，名额释放时按队列顺序通知"},
  {REJECT_DEADLINE_PASSED, "该活动报名已截止",
   "查看同名活动的其他场次，或等待组织者申请延长"},
  {REJECT_PER_USER_LIMIT, "超出本票种限购张数",
   "减少本次提交张数，或改用其他票种"},
  {REJECT_PHONE_INVALID, "手机号格式不正确",
   "填写 11 位手机号后重新提交"},
  {REJECT_VERSION_STALE, "页面信息已过期",
   "返回上一步刷新，按最新名额与单价重新提交"},
  {REJECT_SALE_STOPPED, "该票种已停售",
   "选择同场次其他票种，或联系组织者在界面6 恢复开售"},
  {REJECT_DUPLICATE_SUBMIT, "本次提交此前已受理",
   "直接查看已生成的报名记录，不要重复提交"},
  {REJECT_NOT_AUTHORIZED, "当前角色无权执行该操作",
   "改用对应角色的界面，本次尝试已记入日志"},
  {REJECT_FIELD_INVALID, "填写内容不符合要求",
   "按提示修改该字段后重新提交"},
  {REJECT_STATE_FORBIDDEN, "该状态变更不被允许",
   "查看状态图中允许的转换路径，必要时走审批"},
  {REJECT_QUOTA_BELOW_USED, "目标名额低于当前有效占用",
   "先把下限调到不小于已确认、待支付与递补待确认之和"},
  {REJECT_LOGIN_LOCKED, "账号已锁定",
   "等待锁定时长结束，或联系管理员在界面1 解锁"},
  {REJECT_CREDENTIAL_WRONG, "手机号或密码不正确",
   "重新输入；连续失败将触发锁定"},
  {REJECT_PARAM_INVALID, "输入无法识别",
   "按提示的格式重新输入"},
{REJECT_SNAPSHOT_EXPIRED, "名单快照下载链接已过期",
   "回到界面9 重新导出，快照按导出时点重新取数"},
{REJECT_EXTENSION_INVALID, "延长后的截止时间不合法",
   "改为晚于当前截止时间且晚于当前服务器时间的时刻"},
};

Result Of(RejectCode code) {
  return Of(code, "");
}

Result Of(RejectCode code, const std::string& detail) {
  for (size_t i = 0; i < sizeof(kTable) / sizeof(kTable[0]); ++i) {
    if (kTable[i].code == code) {
      std::string reason = kTable[i].reason;
      if (!detail.empty()) reason += "：" + detail;
      return Result::Fail(code, reason, kTable[i].next);
    }
  }
  return Result::Fail(code, "操作未完成", "请按界面提示重试");
}

}  // namespace RejectCatalog

namespace str {

std::string Trim(const std::string& text) {
  size_t b = 0;
  size_t e = text.size();
  while (b < e && (isspace(static_cast<unsigned char>(text[b])) ||
                   text[b] == '\r' || text[b] == '\n')) ++b;
  while (e > b && (isspace(static_cast<unsigned char>(text[e - 1])) ||
                   text[e - 1] == '\r' || text[e - 1] == '\n')) --e;
  return text.substr(b, e - b);
}

std::vector<std::string> Split(const std::string& text, char sep) {
  std::vector<std::string> out;
  std::string cur;
  std::istringstream is(text);
  while (std::getline(is, cur, sep)) out.push_back(cur);
  if (!text.empty() && text[text.size() - 1] == sep) out.push_back("");
  return out;
}

std::string Join(const std::vector<std::string>& parts,
                 const std::string& sep) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i) out += sep;
    out += parts[i];
  }
  return out;
}

bool ParseInt(const std::string& text, int* out) {
  std::string s = Trim(text);
  if (s.empty()) return false;
  char* end = NULL;
  int64_t v = static_cast<int64_t>(strtoll(s.c_str(), &end, 10));
  if (end == s.c_str() || *end != '\0') return false;
  // 超出 int 表示范围时拒绝，避免静默截断成相反数
  if (v > 2147483647LL || v < -2147483648LL) return false;
  *out = static_cast<int>(v);
  return true;
}

bool ParseLong(const std::string& text, int64_t* out) {
  std::string s = Trim(text);
  if (s.empty()) return false;
  char* end = NULL;
  int64_t v = strtoll(s.c_str(), &end, 10);
  if (end == s.c_str() || *end != '\0') return false;
  *out = v;
  return true;
}

bool ParseDouble(const std::string& text, double* out) {
  std::string s = Trim(text);
  if (s.empty()) return false;
  char* end = NULL;
  double v = strtod(s.c_str(), &end);
  if (end == s.c_str() || *end != '\0') return false;
  *out = v;
  return true;
}

std::string ToLower(std::string text) {
  for (size_t i = 0; i < text.size(); ++i) {
    text[i] = static_cast<char>(tolower(static_cast<unsigned char>(text[i])));
  }
  return text;
}

std::string ToUpper(std::string text) {
  for (size_t i = 0; i < text.size(); ++i) {
    text[i] = static_cast<char>(toupper(static_cast<unsigned char>(text[i])));
  }
  return text;
}

bool Contains(const std::string& haystack, const std::string& needle) {
  return needle.empty() || haystack.find(needle) != std::string::npos;
}

std::string MaskPhone(const std::string& phone) {
  if (phone.size() != 11) return phone;
  return phone.substr(0, 3) + "****" + phone.substr(7);
}

bool IsValidPhone(const std::string& phone) {
  if (phone.size() != 11) return false;
  if (phone[0] != '1') return false;
  for (size_t i = 0; i < phone.size(); ++i) {
    if (!isdigit(static_cast<unsigned char>(phone[i]))) return false;
  }
  return true;
}

std::string Num(int64_t v) {
  std::ostringstream os;
  os << v;
  return os.str();
}

std::string Yuan(int64_t cents) {
  char buf[32];
  // 先取绝对值再拼符号：负数金额保留负号，分位不出现负号
  bool negative = cents < 0;
  int64_t absolute = negative ? -cents : cents;
  int64_t yuan = absolute / 100;
  int64_t fen = absolute % 100;
  snprintf(buf, sizeof(buf), "%s%" PRId64 ".%02" PRId64,
           negative ? "-" : "", yuan, fen);
  return buf;
}

std::string MakeEntryCode(const std::string& enrollNo) {
  // 校验位取报名编号各位数字之和模 10，原型阶段代替二维
  // 码（表 8）
  int sum = 0;
  for (size_t i = 0; i < enrollNo.size(); ++i) {
    if (isdigit(static_cast<unsigned char>(enrollNo[i]))) {
      sum += enrollNo[i] - '0';
    }
  }
  char buf[8];
  snprintf(buf, sizeof(buf), "%03d", sum % 10);
  return enrollNo + "-" + buf;
}

bool MatchEntryCode(const std::string& enrollNo, const std::string& code) {
  return MakeEntryCode(enrollNo) == Trim(code);
}

size_t DisplayWidth(const std::string& text) {
  size_t width = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    size_t extra = 0;
    if (c >= 0xF0) extra = 3;
    else if (c >= 0xE0) extra = 2;
    else if (c >= 0xC0) extra = 1;
    width += CodePointWidth(c, extra);
    i += extra;
  }
  return width;
}

std::string PadRight(std::string text, size_t width) {
  size_t w = DisplayWidth(text);
  while (w < width) {
    text += " ";
    ++w;
  }
  return text;
}

std::string PadLeft(std::string text, size_t width) {
  size_t w = DisplayWidth(text);
  std::string pad;
  while (w < width) {
    pad += " ";
    ++w;
  }
  return pad + text;
}

}  // namespace str
