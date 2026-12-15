// 程序入口：交互界面 / 演示回放 / 自动化测试 三种模式。
// 用法见 PrintUsage，报告第 5 章的运行记录由 --demo 与 --test
// 产生。
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include "api/facade.h"
#include "common/clock.h"
#include "infra/seed.h"
#include "infra/store.h"
#include "ui/console.h"
#include "ui/screens.h"

int RunDemo(const std::string& dataDir);
int RunTests(const std::string& dataDir);

namespace {

void PrintUsage() {
  std::cout
      << "活动票务与报名系统（实验三原型）\n"
      << "\n"
      << "  ticket.exe                交互界面，"
          "按主菜单进九个界面\n"
      << "  ticket.exe --demo         回放演示脚本，输出运行记录\n"
      << "  ticket.exe --test         运行自动化测试（"
          "含并发抢名额）\n"
      << "  ticket.exe --seed         只装载演示数据并落盘后退出\n"
      << "  ticket.exe --script FILE  从文件读取界面输入，"
          "用于留档\n"
      << "  ticket.exe --data DIR     指定数据目录（默认 ./data）\n"
      << "  ticket.exe --advance N    演示开始前把服务器时间推进 "
          "N 分钟\n"
      << "  ticket.exe --help         显示本说明\n"
      << "\n"
      << "演示账号：13800000001/123456 参与者；13900000001/org123456 "
          "组织者；\n"
      << "          13700000001/chk123456 检票人员；10000000001/adm123456 "
          "管理员\n";
}

bool LoadScript(const std::string& path, std::vector<std::string>* out) {
  std::ifstream in(path.c_str());
  if (!in.good()) return false;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size()
        - 1);
    out->push_back(line);
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::string mode = "ui";
  std::string dataDir = "data";
  std::string scriptFile;
  int advance = 0;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--demo" || a == "-d") {
      mode = "demo";
    } else if (a == "--test" || a == "-t") {
      mode = "test";
    } else if (a == "--seed") {
      mode = "seed";
    } else if (a == "--ui") {
      mode = "ui";
    } else if (a == "--help" || a == "-h") {
      PrintUsage();
      return 0;
    } else if (a == "--data" && i + 1 < argc) {
      dataDir = argv[++i];
    } else if (a == "--script" && i + 1 < argc) {
      scriptFile = argv[++i];
    } else if (a == "--advance" && i + 1 < argc) {
      str::ParseInt(argv[++i], &advance);
    } else {
      std::cout << "无法识别的参数：" << a << "\n\n";
      PrintUsage();
      return 2;
    }
  }

  ui::InitConsole();
  // 数据目录用 std::filesystem 建，避免依赖 system() 调用
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::u8path(dataDir), ec);
  (void)ec;
  Facade::Instance().repo()->SetDataDir(dataDir);
  Facade::Instance().Rebuild();
  if (advance > 0) ServerClock::Instance().Advance(advance *
      ServerClock::kMinute);

  if (mode == "test") return RunTests(dataDir);
  if (mode == "demo") {
    int code = RunDemo(dataDir);
    Facade::Instance().repo()->SaveAll(dataDir);
    return code;
  }
  if (mode == "seed") {
    SeedInfo info = LoadSeedData(Facade::Instance().repo());
    std::cout << "已装载演示数据："
        "账号 " << info.accounts << "，活动 "
              << info.activities << "，"
                  "场次 " << info.sessions << "，票种 "
              << info.ticketTypes << "，报名 " << info.enrollments << "\n";
    std::cout << (Facade::Instance().repo()->SaveAll(dataDir)
                      ? "已写入 " + dataDir + " 目录\n"
                      : "写入失败\n");
    return 0;
  }

  // 交互模式：若上一轮有落盘数据就接着用，否则装载演示
  // 数据
  if (!Facade::Instance().repo()->HasSavedData(dataDir) ||
      !Facade::Instance().repo()->LoadAll(dataDir)) {
    LoadSeedData(Facade::Instance().repo());
    std::cout << "已装载演示数据（首次运行）\n";
  }
  if (!scriptFile.empty()) {
    std::vector<std::string> lines;
    if (!LoadScript(scriptFile, &lines)) {
      std::cout << "读不到脚本文件：" << scriptFile << "\n";
      return 2;
    }
    ui::PushInput(lines);
  }
  ConsoleApp app;
  int code = app.Run();
  if (scriptFile.empty()) Facade::Instance().repo()->SaveAll(dataDir);
  return code;
}
