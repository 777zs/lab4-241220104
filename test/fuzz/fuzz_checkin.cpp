// 模糊测试入口：把文件内容当作检票核验台的输入串交给 CheckinService。
// 编译：afl-clang-fast++ -fsanitize=address
// 运行：afl-fuzz -i seeds -o out -- ./fuzz_checkin @@
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>

#include "api/facade.h"
#include "common/clock.h"
#include "infra/seed.h"
#include "infra/store.h"

namespace {

// 只初始化一次：afl 的 fork server 在父进程里完成，子进程共享
Facade& Prepare() {
  Facade& f = Facade::Instance();
  ServerClock::Instance().SetNow(1732000000);
  LoadSeedData(f.repo());
  return f;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 0;
  std::ifstream in(argv[1], std::ios::in | std::ios::binary);
  if (!in.good()) return 0;
  std::string input((std::istreambuf_iterator<char>(in)),
                    std::istreambuf_iterator<char>());
  if (input.empty()) return 0;
  if (input.size() > 4096) input.resize(4096);

  Facade& f = Prepare();
  // 检票人员 4001 已授权活动 5001
  VerifyResult v = f.checkin()->verify(input, 4001);
  // 结果只用于让编译器保留调用，不作为判定依据
  return v.base.ok ? 0 : 0;
}