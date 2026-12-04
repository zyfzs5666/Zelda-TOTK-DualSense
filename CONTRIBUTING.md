# Contributing / 开发说明

Install PowerShell and an x64 [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) toolchain or use [MSYS2 CLANG64](https://www.msys2.org/docs/environments/). Put the toolchain on PATH or pass the full clang.exe path to build.ps1. Game files are unnecessary for building or running the automated tests.

    pwsh -File build.ps1
    pwsh -File tests/test.ps1
    pwsh -File package.ps1 -Version 1.0.0-rc.1

Fork the repository, create a branch and include reproduction steps and test results in your pull request. Include which scenarios used real hardware. Keep core effect tuning changes small and name the game build used to verify runtime address changes.

请注明 Windows 版本、手柄及连接方式。运行测试后再提交。报告游戏事件问题时请包含游戏与 Recomp 版本和复现步骤。请使用脱敏日志节选，并将 ROM、存档、密钥和个人配置留在本地。
