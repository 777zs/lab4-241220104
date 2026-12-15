// ServerClock 实现：统一取一次系统时间，之后全部加上测试
// 偏移。
#include "common/clock.h"

#include <cstdint>
#include <ctime>
#include <cstdio>
#include <sstream>
#include <string>

ServerClock::ServerClock() {
  base_ = static_cast<int64_t>(time(NULL));
  offset_ = 0;
}

ServerClock& ServerClock::Instance() {
  static ServerClock instance;
  return instance;
}

int64_t ServerClock::Now() const {
  // base_ 在进程启动时取一次，之后不再调系统调用：
  // 一是让同一次演示里的时间单调，二是让 Advance 之后所有
  // 判定同步变化。
  return base_ + offset_;
}

void ServerClock::Advance(int seconds) {
  offset_ += seconds;
}

void ServerClock::SetNow(int64_t epochSeconds) {
  base_ = static_cast<int64_t>(time(NULL));
  offset_ = epochSeconds - base_;
}

std::string ServerClock::Format(int64_t epochSeconds) {
  time_t t = static_cast<time_t>(epochSeconds);
  std::tm local;
#ifdef _WIN32
  localtime_s(&local, &t);
#else
  localtime_r(&t, &local);
#endif
  char buf[32];
  strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &local);
  return buf;
}

std::string ServerClock::FormatDate(int64_t epochSeconds) {
  time_t t = static_cast<time_t>(epochSeconds);
  std::tm local;
#ifdef _WIN32
  localtime_s(&local, &t);
#else
  localtime_r(&t, &local);
#endif
  char buf[16];
  strftime(buf, sizeof(buf), "%Y-%m-%d", &local);
  return buf;
}

bool ServerClock::Parse(const std::string& text, int64_t* out) {
  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  std::istringstream is(text);
  char c1, c2;
  if (!(is >> y >> c1 >> mo >> c2 >> d)) return false;
  if (c1 != '-' || c2 != '-') return false;
  if (is >> h) {
    if (h < 0 || h > 23) return false;
    char colon;
    if (is >> colon >> mi) {
      if (colon != ':' || mi < 0 || mi > 59) return false;
    }
  }
  if (y < 2000 || mo < 1 || mo > 12 || d < 1 || d > 31) return false;
  std::tm local;
  local.tm_year = y - 1900;
  local.tm_mon = mo - 1;
  local.tm_mday = d;
  local.tm_hour = h;
  local.tm_min = mi;
  local.tm_sec = 0;
  local.tm_isdst = -1;
  time_t tt = mktime(&local);
  if (tt == static_cast<time_t>(-1)) return false;
  *out = static_cast<int64_t>(tt);
  return true;
}

int64_t ServerClock::SecondsUntil(int64_t when) const {
  int64_t left = when - Now();
  return left > 0 ? left : 0;
}

std::string ServerClock::RemainingText(int64_t deadline) const {
  int64_t left = SecondsUntil(deadline);
  if (left == 0) return "已超时";
  std::ostringstream os;
  if (left >= kHour) {
    os << left / kHour << " 小时 " << (left % kHour) / kMinute << " 分";
  } else if (left >= kMinute) {
    os << left / kMinute << " 分 " << left % 60 << " 秒";
  } else {
    os << left << " 秒";
  }
  return os.str();
}
