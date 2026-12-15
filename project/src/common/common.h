// M12 公共契约：枚举、常量与工具函数。
// 本文件的取值与实验二《报告表 5》逐字一致，界面提示与
// 状态判定都取这里，
// 避免各处自己写一份字符串（REQ-033、REQ-024）。
#ifndef SRC_COMMON_COMMON_H_
#define SRC_COMMON_COMMON_H_

#include <cstdint>
#include <string>
#include <vector>

// 四类账号角色（实验一 REQ-001、REQ-002）
enum Role {
  ROLE_PARTICIPANT = 0,   // 参与者
  ROLE_ORGANIZER = 1,     // 组织者
  ROLE_TICKET_CHECKER = 2,  // 检票人员
  ROLE_ADMIN = 3          // 管理员
};

// 活动状态七值（REQ-003、REQ-004）
enum ActivityStatus {
  ACT_DRAFT = 0,        // 草稿
  ACT_PENDING_REVIEW,   // 待审核
  ACT_PUBLISHED,        // 已发布
  ACT_ENROLLING,        // 报名中
  ACT_ENROLL_CLOSED,    // 已截止
  ACT_FINISHED,         // 已结束
  ACT_CANCELED          // 已取消
};

// 报名记录状态九值：前八个即 REQ-024 列举的状态，第九个
// 是本设计补充的终止态
// （实验二 3.7 节：候补记录在报名截止后的去向）
enum EnrollmentStatus {
  ENR_PENDING_PAYMENT = 0,  // 待支付
  ENR_CONFIRMED,            // 已确认
  ENR_WAITLISTED,           // 候补中
  ENR_REPLACEMENT_PENDING,  // 递补待确认
  ENR_CHECKED_IN,           // 已签到
  ENR_ABSENT,               // 已缺席
  ENR_CANCELED,             // 已取消
  ENR_REFUNDED,             // 已退款
  ENR_WAITLIST_CLOSED       // 候补已结束（本设计新增）
};

// 组织者资质四态（REQ-025）
enum QualificationStatus {
  QUAL_NOT_SUBMITTED = 0,  // 待提交
  QUAL_PENDING,            // 待审核
  QUAL_APPROVED,           // 已通过
  QUAL_REJECTED            // 已驳回
};

// 审核结论两值，驳回须填理由（REQ-004、REQ-010、REQ-025、REQ-026）
enum ReviewResult {
  REVIEW_APPROVED = 0,
  REVIEW_REJECTED
};

// 通知类型（REQ-010、REQ-012、REQ-021、REQ-026、REQ-035）
enum NoticeType {
  NOTICE_REPLACEMENT = 0,   // 递补通知
  NOTICE_KEY_CHANGE,        // 关键信息变更生效
  NOTICE_DEADLINE_EXT,      // 延长报名生效
  NOTICE_ACTIVITY_CANCELED,  // 活动取消
  NOTICE_REVIEW_RESULT      // 审核结果
};

// 日志的操作类型十三类（REQ-015）
enum LogType {
  LOG_LOGIN = 0,
  LOG_REGISTER,
  LOG_ACCOUNT_UNLOCK,
  LOG_ACTIVITY_CREATE,
  LOG_ACTIVITY_REVIEW,
  LOG_QUOTA_ADJUST,
  LOG_ENROLL_SUBMIT,
  LOG_ENROLL_CANCEL,
  LOG_REPLACEMENT_CONFIRM,
  LOG_PAYMENT_MARK,
  LOG_CHECKIN,
  LOG_CHECKIN_REVOKE,
  LOG_ROSTER_EXPORT
};

// 八类拒绝场景（REQ-033 验收方法里逐条列出的那八种）
enum RejectCode {
  REJECT_NONE = 0,
  REJECT_QUOTA_FULL,        // 名额已满
  REJECT_DEADLINE_PASSED,   // 报名已截止
  REJECT_PER_USER_LIMIT,    // 超过限购
  REJECT_PHONE_INVALID,     // 手机号非法
  REJECT_VERSION_STALE,     // 版本失配
  REJECT_SALE_STOPPED,      // 票种已停售
  REJECT_DUPLICATE_SUBMIT,  // 重复提交
  REJECT_NOT_AUTHORIZED,    // 越权操作
  REJECT_FIELD_INVALID,     // 其他字段校验失败（精确到字段）
  REJECT_STATE_FORBIDDEN,   // 状态机禁止的转换
  REJECT_QUOTA_BELOW_USED,  // 名额调整低于有效占用
  REJECT_LOGIN_LOCKED,      // 账号锁定
  REJECT_CREDENTIAL_WRONG,  // 口令或账号不对
  REJECT_PARAM_INVALID,     // 输入无法解析
  REJECT_EXTENSION_INVALID,  // 延长申请的时间不合法
  REJECT_SNAPSHOT_EXPIRED    // 导出快照下载链接已失效
};

const char* RoleName(Role role);
const char* ActivityStatusName(ActivityStatus status);
const char* EnrollmentStatusName(EnrollmentStatus status);
const char* QualificationStatusName(QualificationStatus status);
const char* ReviewResultName(ReviewResult result);
const char* NoticeTypeName(NoticeType type);
const char* LogTypeName(LogType type);

// 常量集中在此，界面上要显示的时限文案也从这里出，避
// 免两处数字对不上
namespace limits {
const int kReplacementWindowMinutes = 30;   // REQ-021 递补确认时限
const int kDownloadWindowMinutes = 30;      // REQ-029 导出链接时效
const int kMaxLoginFailures = 5;            // REQ-028 失败锁定阈值
const int kLockMinutes = 30;                // REQ-028 锁定时长
const int kMaxOverdueTimes = 2;             // REQ-021 连续逾期上限
const int kLogRetentionDays = 365;          // REQ-015 保留一年
const int kSnapshotKeepDays = 7;            // 快照文件本地留档天数
const int kQueryPageSize = 20;              // 列表一屏条数
const int kPerUserLimitMax = 4;             // REQ-007 限购张数上限
const int kMinQuota = 1;                    // REQ-005 票种名额下限
}  // namespace limits

// 一次业务调用的返回：成功带主键或提示，失败带原因与
// 下一步（REQ-033）
struct Result {
  bool ok = false;
  RejectCode code = REJECT_NONE;
  std::string message;    // 给使用者看的一句话，含原因
  std::string nextStep;   // 下一步建议，界面上紧跟原因显示
  std::string refId;      // 报名编号 / 活动编号 / 快照编号等
  int64_t amount = 0;   // 需要带出的数值（名额、位次、行数）

  Result() {}
  static Result Success(const std::string& text, const std::string& id = "");
  static Result Fail(RejectCode code, const std::string& reason,
                     const std::string& next);
};

// 拒绝原因目录：错误码到"原因＋下一步"文案的唯一映射（M12、REQ-033）。
// 八类之外的校验失败也走这里，保证界面上不出现光秃秃
// 的"操作失败"。
namespace RejectCatalog {
Result Of(RejectCode code);
Result Of(RejectCode code, const std::string& detail);
}  // namespace RejectCatalog

// 字符串与格式化工具
namespace str {
std::string Trim(const std::string& text);
std::vector<std::string> Split(const std::string& text, char sep);
std::string Join(const std::vector<std::string>& parts,
                 const std::string& sep);
bool ParseInt(const std::string& text, int* out);
bool ParseLong(const std::string& text, int64_t* out);
bool ParseDouble(const std::string& text, double* out);
std::string ToLower(std::string text);
std::string ToUpper(std::string text);
bool Contains(const std::string& haystack, const std::string& needle);
// 手机号脱敏：中间四位打星（REQ-029）
std::string MaskPhone(const std::string& phone);
bool IsValidPhone(const std::string& phone);
// 金额以"分"为单位存整数，避免浮点误差（表 7 的 price 为 DECIMAL）
std::string Yuan(int64_t cents);
// 整数转字符串（各层拼提示文案都要用，避免到处写 ostringstream）
std::string Num(int64_t v);
// 入场码：报名编号 + 校验位（实验二表 8 里"不接闸机"的替
// 代实现）
std::string MakeEntryCode(const std::string& enrollNo);
bool MatchEntryCode(const std::string& enrollNo, const std::string& code);
std::string PadRight(std::string text, size_t width);
std::string PadLeft(std::string text, size_t width);
// 中文按显示宽度对齐时用的粗略宽度估算（CJK 记 2）
size_t DisplayWidth(const std::string& text);
}  // namespace str

#endif  // SRC_COMMON_COMMON_H_
