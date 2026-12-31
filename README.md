# Windows SIP 语音客户端

计算机网络实验大作业。基于 PJSIP 2.17-dev，包含 Windows 图形客户端和 Ubuntu 命令行端。

Windows 界面支持拨号、接听、拒接和挂断，显示来电地址、振铃、接通及结束状态。Ubuntu 端可以发送测试音并保存接收录音。两端已完成校园网内的双向呼叫测试。

## 下载运行

下载 [BSipPhone-Windows-x64-v1.0.0.zip](https://raw.githubusercontent.com/yvh003-cpu/computer-network-experiment/main/BSipPhone-Windows-x64-v1.0.0.zip)，解压后打开 `BSipPhone.exe` 即可运行，无需编译。程序会在运行目录保存通话日志。

1. 填写本机实际 IPv4、SIP 端口和 RTP 基端口。RTP 基端口使用偶数。
2. 点击“启动”，等窗口显示“就绪”。
3. 填写对方 SIP 地址，点击“拨号”。地址中的端口填写对方的 SIP 监听端口。
4. 收到来电时点击“接听”，结束时点击“挂断 / 拒接”。

程序使用系统默认麦克风和扬声器。两台机器需要能够互发 UDP 数据。本次使用校园网直拨，未测试跨 NAT 通话。

## Windows 编译

安装 Visual Studio 2022 桌面 C++ 工作负载和 Windows SDK。原实验使用 v143 工具集、SDK 10.0.22000.0。

在仓库首页点击 **Code → Download ZIP** 下载源码，解压后从包含 `windows` 和 `third_party` 文件夹的项目根目录打开 PowerShell，执行以下命令。

```powershell
tar.exe -xzf .\third_party\pjproject-source.tar.gz -C .\third_party
.\windows\Build.ps1
```

脚本采用 Release-Static x64 配置，生成 `release/BSipPhone.exe` 和原版对照程序 `release/pjsua.exe`。SDK 版本不同时，用 `-WindowsSdk` 参数指定本机安装的版本。详细说明见 `docs/BUILD_WINDOWS.md`。

编译后可运行本机互拨测试。

```powershell
python .\windows\verify_local.py
```

需要 Python 3。测试使用回环地址和合成音，结果保存在 `logs/windows-local-*`。安装 Pillow 后还会保存窗口截图。

## 文件说明

| 文件 | 内容 |
| --- | --- |
| `windows/phone.cpp` | Win32 窗口、按钮操作、通话线程和状态显示 |
| `windows/Build.ps1` | Windows 构建脚本 |
| `windows/verify_local.py` | 本机 SIP/RTP 与接收音频测试 |
| `handoff_A/voip.c`、`handoff_A/voip.h` | 两端共用的通话模块 |
| `handoff_A/cli.cpp` | Ubuntu 命令行端 |
| `third_party/pjproject-source.tar.gz` | 实验使用的 PJSIP 源码 |
| `docs/BUILD_WINDOWS.md` | Windows 编译与运行说明 |

## Ubuntu 端

安装 C/C++ 编译工具及相关系统开发依赖后，从项目根目录执行以下命令。

```bash
tar -xzf third_party/pjproject-source.tar.gz -C third_party
cd third_party/pjproject
./configure --disable-video
make dep
make
cd ../..
make -C handoff_A PJPROJECT="$(pwd)/third_party/pjproject"
```

编译完成后，执行 `bash handoff_A/start_ubuntu.sh 本机IPv4 SIP端口 RTP基端口`，将三个参数替换为实际值。程序就绪后可输入 `dial sip:user@ip:port`、`answer`、`hangup` 或 `quit`。接收录音在退出时完成写入。

## 开源来源

PJSIP 上游仓库为 [pjsip/pjproject](https://github.com/pjsip/pjproject)，实验使用提交 `48dc4655e302e8f865ef78f1056766547238fe05`。Windows 界面与构建代码位于 `windows/`，同组共用模块和 Ubuntu 端位于 `handoff_A/`。上游源码归档保留原样。许可文本 `COPYING` 随上游源码及 Windows 程序包提供。
