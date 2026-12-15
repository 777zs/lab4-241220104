// 界面层的输入输出原语（控制台）。
// 输入既可以来自键盘，也可以由演示脚本喂进来，
// 这样留档的运行记录走的仍是同一套界面代码（报告第 5
// 章）。
#ifndef SRC_UI_CONSOLE_H_
#define SRC_UI_CONSOLE_H_

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "common/common.h"

namespace ui {

// 控制台中文输出需要切到 UTF-8 代码页
void InitConsole();

// 演示脚本：把要输入的串按顺序压入，ReadLine 优先取这里
void PushInput(const std::string& line);
void PushInput(const std::vector<std::string>& lines);
bool ScriptPending();

std::string ReadLine(const std::string& prompt);
int ReadInt(const std::string& prompt, int low, int high);
int64_t ReadLong(const std::string& prompt, int64_t low, int64_t high);
bool ReadYesNo(const std::string& prompt);
// 带默认值的输入：直接回车即取默认值
std::string Ask(const std::string& prompt, const std::string& dflt);
// 读一个时刻：可输入分钟数，也可输入 YYYY-MM-DD HH:MM
int64_t ReadDeadline(const std::string& prompt);
void Pause();

void Title(const std::string& text);
void Rule(char ch = '-');
void Blank();
void Show(const std::string& text);
void ShowKeyValue(const std::string& key, const std::string& value);
void ShowResult(const Result& r);
void ShowLines(const std::vector<std::string>& lines);
void ShowTable(const std::vector<std::string>& headers,
               const std::vector<std::vector<std::string> >& rows);

// 返回 0 表示退出当前界面，否则返回所选序号（1 起）
int Choose(const std::string& title,
           const std::vector<std::string>& items);

}  // namespace ui

#endif  // SRC_UI_CONSOLE_H_
