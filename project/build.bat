@echo off
rem 活动票务与报名系统：MinGW g++ 编译脚本（实验三 4.2 节）
rem 用法：build.bat            只编译
rem       build.bat run        编译后跑交互界面
rem       build.bat demo       编译后回放演示脚本，输出到 run-log\demo.txt
rem       build.bat test       编译后跑自动化测试
rem       build.bat lint       用 cpplint 检查代码风格

setlocal
set GXX=g++
if exist "D:\mingw64\mingw64\bin\g++.exe" set GXX=D:\mingw64\mingw64\bin\g++.exe
set FLAGS=-std=c++17 -Wall -Wextra -O2 -Isrc
set OUT=bin
set EXE=%OUT%\ticket.exe

if not exist %OUT% mkdir %OUT%
if not exist run-log mkdir run-log

set SRCS=src\common\common.cpp src\common\clock.cpp src\common\crypto.cpp ^
         src\domain\domain.cpp ^
         src\infra\store.cpp src\infra\csv_store.cpp src\infra\seed.cpp ^
         src\services\core_services.cpp src\services\enrollment_service.cpp ^
         src\services\support_services.cpp src\services\review_export.cpp ^
         src\services\jobs.cpp ^
         src\api\facade.cpp ^
         src\ui\console.cpp src\ui\screens.cpp src\ui\screens_manage.cpp ^
         src\ui\screens_ops.cpp ^
         src\demo.cpp src\tests.cpp src\main.cpp

echo 正在编译（%GXX%）...
%GXX% %FLAGS% %SRCS% -o %EXE%
if errorlevel 1 (
    echo 编译失败
    exit /b 1
)
echo 编译完成：%EXE%

if "%1"=="run" goto run
if "%1"=="demo" goto demo
if "%1"=="test" goto test
if "%1"=="lint" goto lint
goto end

:run
%EXE%
goto end

:demo
%EXE% --demo > run-log\demo.txt 2>&1
echo 运行记录已写入 run-log\demo.txt
type run-log\demo.txt
goto end

:test
%EXE% --test > run-log\test.txt 2>&1
echo 测试结果已写入 run-log\test.txt
type run-log\test.txt
goto end

:lint
rem <chrono> 触发的 build/c++11 规则与本项目无关（时间戳用整型秒），故过滤
python tools\cpplint.py --filter=-build/c++11 ^
    src\common\*.h src\common\*.cpp src\domain\*.h src\domain\*.cpp ^
    src\infra\*.h src\infra\*.cpp src\services\*.h src\services\*.cpp ^
    src\api\*.h src\api\*.cpp src\ui\*.h src\ui\*.cpp src\*.cpp
goto end

:end
endlocal
