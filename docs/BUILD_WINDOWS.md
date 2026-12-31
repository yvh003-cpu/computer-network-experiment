# Windows 构建与运行

## 源码和编译环境

- PJSIP 2.17-dev，Git 提交 `48dc4655e302e8f865ef78f1056766547238fe05`。交接包源码归档的 SHA-256 为 `77b3edbd022a605bf2046116cdb1b594e9a558a676cb0476db96cf11eb078c1c`。
- 实测用 Visual Studio 2022 Community 17.4.3（桌面 C++ 工作负载）、MSBuild 17.4.1.60106、MSVC x64 19.34.31937（v143）、Windows SDK 10.0.22000.0。项目统一采用 `Release-Static|x64` 和静态 CRT（`/MT`）。
- `windows/phone.cpp` 是 Win32 GUI，`handoff_A/voip.c` 和 `voip.h` 来自 A 的交接包。模块以 C 方式编译。
- 若从本项目的源码 ZIP 开始，在解压目录根目录执行第一条命令。从原 Windows 工作区重建且 `third_party/pjproject/` 已存在时，直接执行第二条。

```powershell
tar.exe -xzf .\third_party\pjproject-source.tar.gz -C .\third_party
.\windows\Build.ps1
```

构建脚本会从实际安装的 Visual Studio 定位 MSBuild。SDK 版本不同可用 `-WindowsSdk` 传入已安装版本。脚本用上游解决方案构建原版 PJSUA，并根据原版 `pjsua.vcxproj` 生成 GUI 工程，复用其包含目录、系统链接库及 `libpjproject` 引用。`config_site.h` 包含上游 Windows 配置样例。完整构建日志在 `logs/pjsua-build.log` 和 `logs/gui-build.log`。

## 运行发布版

从 `release` 目录运行两个 x64 可执行文件。`BSipPhone.exe` 是最终 GUI，`pjsua.exe` 是对照端。`dumpbin /dependents` 列出的直接依赖均为 Windows 系统 DLL。发布目录包含上游 `COPYING`，对应源码随源码 ZIP 提供。

```powershell
Set-Location .\release
.\pjsua.exe --version
.\BSipPhone.exe
```

GUI 默认本机地址为 `127.0.0.1`，SIP UDP 5060，RTP 基端口 4200。跨机前把本机 IPv4 改为对端可访问的地址，点击「启动」。输入对方 SIP URI 后拨号。来电时使用「接听」或「挂断 / 拒接」。正常启动使用系统默认麦克风与扬声器。SIP 日志写到启动目录的 `softphone-日期-时间-PID.log`，请从可写目录启动。关闭窗口会在工作线程结束会话并关闭模块。

从项目根目录运行 `python .\windows\verify_local.py` 可以复测本机两端真实 SIP/RTP。脚本使用 Python 3，并在 Pillow 可用时捕获 GUI 窗口截图。独立测试日志和 WAV 写入各自的 `logs/windows-local-*` 目录。测试使用空设备与合成音，SIP 15060/15062，RTP 基端口 14200/14000。

