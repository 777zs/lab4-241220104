// 控制台界面原语实现。
#include <cstdint>
#include <deque>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "common/clock.h"
#include "ui/console.h"

namespace ui {
namespace {

std::deque<std::string> g_script;
bool g_consoleReady = false;

std::string Consume(const std::string& prompt) {
  if (!g_script.empty()) {
    std::string line = g_script.front();
    g_script.pop_front();
    std::cout << prompt << line << std::endl;   // 回显，便于留档
    return line;
  }
  std::cout << prompt << std::flush;
  std::string line;
  if (!std::getline(std::cin, line)) return "";
  return line;
}

}  // namespace

void InitConsole() {
  if (g_consoleReady) return;
#ifdef _WIN32
  // 输出与输入都切到 UTF-8，否则中文提示在 cmd 下是乱码
  SetConsoleOutputCP(65001);
  SetConsoleCP(65001);
#endif
  g_consoleReady = true;
}

void PushInput(const std::string& line) { g_script.push_back(line); }

void PushInput(const std::vector<std::string>& lines) {
  for (size_t i = 0; i < lines.size(); ++i) g_script.push_back(lines[i]);
}

bool ScriptPending() { return !g_script.empty(); }

std::string ReadLine(const std::string& prompt) {
  return str::Trim(Consume(prompt));
}

int ReadInt(const std::string& prompt, int low, int high) {
  for (int attempt = 0; attempt < 3; ++attempt) {
    std::string text = ReadLine(prompt);
    if (text.empty()) continue;
    int v = 0;
    if (str::ParseInt(text, &v) && v >= low && v <= high) return v;
    Show("请输入 " + str::Num(low) + " 到 " + str::Num(high) +
         " 之间的整数，刚才的输入是：" + text);
  }
  return 0;
}

int64_t ReadLong(const std::string& prompt, int64_t low, int64_t high) {
  for (int attempt = 0; attempt < 3; ++attempt) {
    std::string text = ReadLine(prompt);
    int64_t v = 0;
    if (str::ParseLong(text, &v) && v >= low && v <= high) return v;
    Show("请输入 " + str::Num(low) + " 到 " + str::Num(high) + " "
        "之间的数字");
  }
  return 0;
}

bool ReadYesNo(const std::string& prompt) {
  std::string text = str::ToLower(ReadLine(prompt + "（y/n）"));
  return text == "y" || text == "yes" || text == "是";
}

std::string Ask(const std::string& prompt, const std::string& dflt) {
  std::string v = ReadLine(prompt + "（默认 " + dflt + "）");
  return v.empty() ? dflt : v;
}

int64_t ReadDeadline(const std::string& prompt) {
  // 支持两种写法：完整时刻，或"从现在起多少分钟"（演示
  // 时限场景更方便）
  std::string text = ReadLine(prompt);
  int64_t mins = 0;
  if (str::ParseLong(text, &mins) && mins > 0 && mins < 100000) {
    return ServerClock::Instance().Now() + mins * ServerClock::kMinute;
  }
  int64_t v = 0;
  if (!ServerClock::Parse(text, &v)) {
    Show("时间格式应为 YYYY-MM-DD HH:MM，或直接输入分钟数");
    return 0;
  }
  return v;
}

void Pause() {
  if (!g_script.empty() && g_script.front() == "") g_script.pop_front();
  ReadLine("按回车继续...");
}

void Title(const std::string& text) {
  Rule('=');
  std::cout << "  " << text << std::endl;
  Rule('=');
}

void Rule(char ch) {
  std::string line(72, ch);
  std::cout << line << std::endl;
}

void Blank() { std::cout << std::endl; }

void Show(const std::string& text) { std::cout << text << std::endl; }

void ShowKeyValue(const std::string& key, const std::string& value) {
  std::cout << "  " << str::PadRight(key, 14) << "：" << value << std::endl;
}

void ShowResult(const Result& r) {
  if (r.ok) {
    std::cout << "  [成功] " << r.message << std::endl;
  } else {
    std::cout << "  [已拒绝] " << r.message << std::endl;
  }
  if (!r.nextStep.empty()) {
    std::cout << "  [下一步] " << r.nextStep << std::endl;
  }
  if (!r.refId.empty()) {
    std::cout << "  [标识] " << r.refId << std::endl;
  }
}

void ShowLines(const std::vector<std::string>& lines) {
  for (size_t i = 0; i < lines.size(); ++i) {
    std::cout << "  " << lines[i] << std::endl;
  }
}

void ShowTable(const std::vector<std::string>& headers,
               const std::vector<std::vector<std::string> >& rows) {
  if (headers.empty()) return;
  std::vector<size_t> w(headers.size(), 0);
  for (size_t i = 0; i < headers.size(); ++i) {
    w[i] = str::DisplayWidth(headers[i]);
  }
  for (size_t r = 0; r < rows.size(); ++r) {
    for (size_t c = 0; c < rows[r].size() && c < w.size(); ++c) {
      size_t cw = str::DisplayWidth(rows[r][c]);
      if (cw > w[c]) w[c] = cw;
    }
  }
  std::cout << "  ";
  for (size_t i = 0; i < headers.size(); ++i) {
    std::cout << str::PadRight(headers[i], w[i] + 2);
  }
  std::cout << std::endl;
  std::string sep(2 + w.size() * 2, '-');
  for (size_t i = 0; i < w.size(); ++i) {
    sep += std::string(w[i], '-');
  }
  std::cout << sep << std::endl;
  for (size_t r = 0; r < rows.size(); ++r) {
    std::cout << "  ";
    for (size_t c = 0; c < headers.size(); ++c) {
      std::string cell = c < rows[r].size() ? rows[r][c] : "";
      std::cout << str::PadRight(cell, w[c] + 2);
    }
    std::cout << std::endl;
  }
}

int Choose(const std::string& title, const std::vector<std::string>& items) {
  Title(title);
  for (size_t i = 0; i < items.size(); ++i) {
    std::cout << "  " << str::PadLeft(str::Num(i + 1), 2) << ". " << items[i]
              << std::endl;
  }
  std::cout << "   0. 返回上一级" << std::endl;
  Rule();
  return ReadInt("请选择功能编号：", 0, static_cast<int>(items.size()));
}

}  // namespace ui
