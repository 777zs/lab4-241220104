# 活动票务与报名系统 · 原型实现

软件工程实验三的实现代码。按实验二《需求分析规格说明》的分层结构与 UML 模型写成，
用 C++17 实现了一个命令行原型：业务规则（名额守恒、幂等、状态机、时限、对账、
日志）全部落地，界面部分用控制台文本实现，九个界面按实验二的编号一一对应。

## 目录结构

```
code/
├── src/
│   ├── common/     基础件：枚举与文案目录、服务器时钟、SHA-256
│   ├── domain/     实体：活动、场次、票档、报名记录、候补队列、状态机
│   ├── infra/      存储：14 张表的内存仓储 + CSV 落盘 + 演示数据
│   ├── services/   服务层：六个服务接口与实现、定时任务
│   ├── api/        接口层：登录态、DTO 组装、脱敏口径
│   ├── ui/         界面层：控制台原语与九个界面
│   ├── demo.cpp    演示脚本（--demo）
│   ├── tests.cpp   自动化测试（--test）
│   └── main.cpp    入口
├── tools/cpplint.py        风格检查脚本（Google 风格，随附）
├── run-log/                运行留档：demo.txt / test.txt / cpplint.txt
├── data/                   CSV 数据目录（首次运行自动写入演示数据）
├── schema.sql              14 张表的建表脚本
├── build.bat               编译脚本
└── README.md
```

## 编译

环境：Windows 10/11，MinGW-w64 g++ 15.2.0，C++17。

```bat
build.bat            只编译，产物 bin\ticket.exe
build.bat run        编译后进交互界面
build.bat demo       编译后回放演示脚本，输出写入 run-log\demo.txt
build.bat test       编译后跑自动化测试，输出写入 run-log\test.txt
build.bat lint       用 cpplint 检查风格
```

也可以直接敲命令：

```
g++ -std=c++17 -Wall -Wextra -O2 -Isrc src\**\*.cpp src\*.cpp -o bin\ticket.exe
```

实测编译结果：0 error，0 warning；cpplint 检查 31 个源文件，0 条违规。

## 运行

```
bin\ticket.exe              交互界面（默认）
bin\ticket.exe --demo       回放演示脚本，覆盖八类拒绝、候补递补、撤销签到等
bin\ticket.exe --test       自动化测试，103 条断言
bin\ticket.exe --seed       重新写入演示数据
bin\ticket.exe --data DIR   指定数据目录
bin\ticket.exe --advance N  启动时把服务器时间前推 N 分钟，便于演示时限
```

## 演示数据账号

| 角色 | 手机号 | 口令 | 说明 |
|------|--------|------|------|
| 参与者 | 13800000001 | 123456 | 张士博，已签到一条、候补一条 |
| 参与者 | 13800000003 | 123456 | 王芳，待支付一条 |
| 参与者 | 13800000100 | 123456 | 观众甲，可用来演示正常报名 |
| 组织者 | 13900000001 | org123456 | 白铭洋，资质已通过 |
| 组织者 | 13900000002 | org123456 | 周涛，资质待审核 |
| 检票人员 | 13700000001 | chk123456 | 孙悦，授权活动 5001 |
| 检票人员 | 13700000002 | chk123456 | 洪波，未授权，用于演示越权 |
| 管理员 | 10000000001 | adm123456 | 审批资质、撤销签到、解锁账号 |

演示数据里的名额与记录是配平写的，每张票档都满足 REQ-027 的守恒式，
所以一进去跑对账就是"通过"，异常要靠操作自己制造。

## 代码风格

按 Google C++ 风格（cpplint 为检查工具）：

- 缩进 2 空格，行宽不超过 80 列，函数名大驼峰，变量与参数小驼峰；
- 头文件用 `SRC_<路径>_H_` 形式的包含卫士，与文件在 `src/` 下的相对路径一致；
- 类成员私有并加 `_` 后缀，实体类的字段保持公开，因为它们是数据载体；
- 智能指针优先：账号与票档锁由仓储里的 `std::unique_ptr` 持有，
  业务代码只拿到观察用裸指针；原始 `new` 只在演示数据构造处出现；
- 命名保留实验二 UML 里的 camelCase（如 `enrollStartTime`、`requestToken`），
  以便和设计文档对照；只有 CSV 列名与 `schema.sql` 用下划线风格，
  这是为了让落盘文件能直接对照建表脚本，属于有意的取舍。

`build.bat lint` 用 `--filter=-build/c++11` 跑 cpplint：项目里用 `<chrono>` 取时长的
写法会触发该规则，而本实现的时间统一用"服务器时间戳（秒）"存成整型，
故这条规则不适用于本项目，其余规则全部保留。

## 与实验二设计的对应

| 实验二模型 | 代码位置 |
|------------|----------|
| 六层包图 | `common` / `domain` / `infra` / `services` / `api` / `ui` |
| M1 账号与登录 | `api/facade.cpp`、`services/core_services.cpp` |
| M2 活动管理 | `services/support_services.cpp` |
| M3 报名与名额 | `services/enrollment_service.cpp`、`services/core_services.cpp` |
| M4 候补与递补 | `services/jobs.cpp`、`domain/domain.cpp` 的 `WaitlistQueue` |
| M5 签到核验 | `services/support_services.cpp` |
| M6 审核与导出 | `services/review_export.cpp` |
| M7–M12 支撑模块 | `common/`、`infra/` |
| 表 5 的 9 个报名状态 | `common/common.h` 的 `EnrollmentStatus` |
| 表 6 的 11 条允许 + 8 条禁止转换 | `domain/domain.cpp` 的 `EnrollmentStateMachine` |
| 表 7 的 14 张表 | `schema.sql` 与 `infra/csv_store.cpp` |
| 九个界面 | `ui/screens.cpp`、`ui/screens_manage.cpp`、`ui/screens_ops.cpp` |

设计里没有写死、实现时必须补的细节（例如票档与场次的关联方式、
快照文件的命名、日志故障注入的开关）都在报告第 4 章逐条列出。