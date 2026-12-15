// 服务器时钟（实验二服务类图里的 ServerClock）。
// REQ-010 要求报名起止、30 分钟递补时限、导出时效、日志时
// 间段全部以
// 服务器时间为准，客户端不参与判定，因此把"现在几点"抽
// 成可注入的组件，
// 单元测试里用 Advance() 把时间往前推，才能验证时限逻辑而
// 不是等半小时。
#ifndef SRC_COMMON_CLOCK_H_
#define SRC_COMMON_CLOCK_H_

#include <cstdint>
#include <string>

class ServerClock {
 public:
  // 单例：服务层各处都拿同一个时钟，避免有人直接调系统
  // 时间。
  static ServerClock& Instance();

  // 当前服务器时间，自 1970-01-01 起的秒数。
  int64_t Now() const;

  // 测试与演示用：把服务器时间整体前移若干秒。
  void Advance(int seconds);
  // 演示用：把时间设到一个确定的起点。
  void SetNow(int64_t epochSeconds);
  // 相对偏移（可为负），供定时任务回查历史时点。
  int64_t Offset() const { return offset_; }

  // 格式化成 "YYYY-MM-DD HH:MM:SS"，界面上标注"以服务器时间为
  // 准"。
  static std::string Format(int64_t epochSeconds);
  // 只到日期。
  static std::string FormatDate(int64_t epochSeconds);
  // 解析 "YYYY-MM-DD" 或 "YYYY-MM-DD HH:MM"，失败返回 false。
  static bool Parse(const std::string& text, int64_t* out);
  // 距离某时点还剩多少秒（已过期返回 0）。
  int64_t SecondsUntil(int64_t when) const;
  // 剩余时间的中文描述，用于倒计时提示。
  std::string RemainingText(int64_t deadline) const;

  static const int kMinute = 60;
  static const int kHour = 3600;
  static const int kDay = 86400;

 private:
  ServerClock();
  int64_t base_;    // 进程启动时记录的服务器时间
  int64_t offset_;  // 测试推进的累计偏移
};

#endif  // SRC_COMMON_CLOCK_H_
