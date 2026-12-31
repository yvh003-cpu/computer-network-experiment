#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "voip.h"

namespace {
constexpr UINT EventMessage = WM_APP + 1;
constexpr UINT WorkerFinished = WM_APP + 2;
constexpr COLORREF Background = RGB(243, 247, 250);
constexpr COLORREF TextColor = RGB(26, 47, 57);
constexpr COLORREF Accent = RGB(0, 100, 101);
enum Control { LocalIp = 101, SipPort, RtpPort, Start, Destination, Dial, Answer, Hangup, Status, Detail };
enum class Action { Dial, Answer, Hangup };
enum class Call { Idle, Outgoing, Incoming, Connecting, Connected };

struct Command {
    Action action;
    std::string uri;
};
struct Event {
    std::string state;
    int callId;
    int code;
    std::string detail;
};
struct Endpoint {
    std::string ip;
    unsigned sip;
    unsigned rtp;
};
struct Options {
    bool nullAudio = false;
    std::string log;
    std::string send;
    std::string record;
};

std::string ascii(const std::wstring& value) {
    std::string result;
    result.reserve(value.size());
    for (wchar_t ch : value) {
        if (ch < 32 || ch > 126) return {};
        result.push_back(static_cast<char>(ch));
    }
    return result;
}

std::wstring wide(const std::string& value) {
    if (value.empty()) return {};
    const auto bytes = static_cast<int>(value.size());
    UINT codePage = CP_UTF8;
    int count = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, value.data(), bytes, nullptr, 0);
    if (!count) {
        codePage = CP_ACP;
        count = MultiByteToWideChar(codePage, 0, value.data(), bytes, nullptr, 0);
    }
    std::wstring result(count, L'\0');
    if (count) MultiByteToWideChar(codePage, 0, value.data(), bytes, result.data(), count);
    return result;
}

std::wstring field(HWND parent, int id) {
    wchar_t buffer[512]{};
    GetDlgItemTextW(parent, id, buffer, ARRAYSIZE(buffer));
    return buffer;
}

unsigned port(const std::wstring& text, unsigned max) {
    if (text.empty() || text.size() > 5) return 0;
    unsigned value = 0;
    for (wchar_t ch : text) {
        if (ch < L'0' || ch > L'9') return 0;
        value = value * 10 + (ch - L'0');
    }
    return value >= 1024 && value <= max ? value : 0;
}

Options parseOptions() {
    Options result;
    SYSTEMTIME time{};
    GetLocalTime(&time);
    char defaultLog[80]{};
    sprintf_s(defaultLog, "softphone-%04u%02u%02u-%02u%02u%02u-%lu.log",
              time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute,
              time.wSecond, GetCurrentProcessId());
    result.log = defaultLog;
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return result;
    for (int i = 1; i < count; ++i) {
        const std::wstring arg = args[i];
        if (arg == L"--null-audio") {
            result.nullAudio = true;
        } else if (i + 1 < count && (arg == L"--log" || arg == L"--send-wav" || arg == L"--record-wav")) {
            const auto value = ascii(args[++i]);
            if (value.empty()) continue;
            if (arg == L"--log") result.log = value;
            if (arg == L"--send-wav") result.send = value;
            if (arg == L"--record-wav") result.record = value;
        }
    }
    LocalFree(args);
    return result;
}

class Phone {
public:
    Phone() : options_(parseOptions()) {}
    ~Phone() {
        stopWorker();
        if (worker_.joinable()) worker_.join();
        if (normalFont_) DeleteObject(normalFont_);
        if (titleFont_) DeleteObject(titleFont_);
        if (background_) DeleteObject(background_);
    }

    void create(HWND window) {
        window_ = window;
        dpi_ = GetDpiForWindow(window_);
        if (!dpi_) dpi_ = 96;
        background_ = CreateSolidBrush(Background);
        normalFont_ = CreateFontW(-px(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        titleFont_ = CreateFontW(-px(28), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        label(L"SIP 语音通话", 26, 20, 488, 40, titleFont_);
        label(L"本机 IPv4", 26, 77, 166, 24);
        label(L"SIP 端口", 214, 77, 84, 24);
        label(L"RTP 端口", 313, 77, 84, 24);
        edit(LocalIp, L"127.0.0.1", 26, 106, 172, 15);
        edit(SipPort, L"5060", 214, 106, 82, 5, ES_NUMBER);
        edit(RtpPort, L"4200", 313, 106, 82, 5, ES_NUMBER);
        button(Start, L"启动", 412, 105, 100);
        label(L"对方 SIP 地址", 26, 163, 488, 26);
        edit(Destination, L"sip:ubuntu@10.129.119.88:5060", 26, 193, 486, 500);
        button(Dial, L"拨号", 26, 244, 148);
        button(Answer, L"接听", 195, 244, 148);
        button(Hangup, L"挂断 / 拒接", 364, 244, 148);
        label(L"", 26, 301, 486, 27, nullptr, Status);
        label(L"", 26, 338, 486, 65, nullptr, Detail);
        label(options_.nullAudio ? L"音频模式  空设备 · 用于测试" : L"音频模式  系统默认麦克风和扬声器",
              26, 417, 486, 26);
        show(L"尚未启动", L"跨机通话前，请把本机 IPv4 改成对端可访问的地址。");
        updateButtons();
        SetFocus(GetDlgItem(window_, LocalIp));
    }

    void click(int id) {
        if (closing_ || !IsWindowEnabled(GetDlgItem(window_, id))) return;
        if (id == Start) {
            start();
        } else if (id == Dial || id == Answer || id == Hangup) {
            submit(id);
        }
    }

    void consumeEvents() {
        std::deque<Event> events;
        {
            const std::lock_guard<std::mutex> lock(eventMutex_);
            events.swap(events_);
        }
        if (closing_) return;
        for (const auto& event : events) apply(event);
        updateButtons();
    }

    void onWorkerFinished() {
        consumeEvents();
        if (worker_.joinable()) worker_.join();
        if (closing_) {
            DestroyWindow(window_);
            return;
        }
        busy_ = false;
        ready_ = false;
        call_ = Call::Idle;
        callId_ = -1;
        updateButtons();
    }

    void close() {
        closing_ = true;
        if (worker_.joinable()) {
            show(L"正在退出", L"正在关闭 SIP 会话和音频设备。");
            updateButtons();
            stopWorker();
        } else {
            DestroyWindow(window_);
        }
    }

    HBRUSH paint(HDC dc, HWND control) const {
        SetBkColor(dc, Background);
        SetTextColor(dc, GetDlgCtrlID(control) == Status ? Accent : TextColor);
        return background_;
    }

private:
    int px(int size) const { return MulDiv(size, dpi_, 96); }

    HWND control(const wchar_t* cls, const wchar_t* text, DWORD style, DWORD extended,
                 int x, int y, int w, int h, int id, HFONT font = nullptr) {
        HWND child = CreateWindowExW(extended, cls, text, WS_CHILD | WS_VISIBLE | style,
                                    px(x), px(y), px(w), px(h), window_,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : normalFont_), TRUE);
        return child;
    }

    void label(const wchar_t* text, int x, int y, int w, int h, HFONT font = nullptr, int id = 0) {
        control(L"STATIC", text, SS_NOPREFIX, 0, x, y, w, h, id, font);
    }

    void edit(int id, const wchar_t* text, int x, int y, int w, int limit, DWORD style = 0) {
        HWND child = control(L"EDIT", text, WS_TABSTOP | ES_AUTOHSCROLL | style, WS_EX_CLIENTEDGE,
                             x, y, w, 33, id);
        SendMessageW(child, EM_SETLIMITTEXT, limit, 0);
    }

    void button(int id, const wchar_t* text, int x, int y, int w) {
        control(L"BUTTON", text, WS_TABSTOP | BS_PUSHBUTTON, 0, x, y, w, 37, id);
    }

    void show(const wchar_t* state, const std::wstring& detail) {
        SetDlgItemTextW(window_, Status, state);
        SetDlgItemTextW(window_, Detail, detail.c_str());
    }

    void updateButtons() {
        const bool config = !worker_.joinable() && !closing_;
        for (int id : {LocalIp, SipPort, RtpPort, Start}) EnableWindow(GetDlgItem(window_, id), config);
        const bool canAct = ready_ && !busy_ && !closing_;
        EnableWindow(GetDlgItem(window_, Destination), !closing_ && call_ == Call::Idle);
        EnableWindow(GetDlgItem(window_, Dial), canAct && call_ == Call::Idle);
        EnableWindow(GetDlgItem(window_, Answer), canAct && call_ == Call::Incoming);
        EnableWindow(GetDlgItem(window_, Hangup), canAct && call_ != Call::Idle);
    }

    void start() {
        Endpoint endpoint{ascii(field(window_, LocalIp)), port(field(window_, SipPort), 65535),
                          port(field(window_, RtpPort), 65530)};
        IN_ADDR address{};
        if (InetPtonA(AF_INET, endpoint.ip.c_str(), &address) != 1 || address.S_un.S_addr == INADDR_ANY ||
            !endpoint.sip || !endpoint.rtp || endpoint.rtp % 2 ||
            (endpoint.sip >= endpoint.rtp && endpoint.sip <= endpoint.rtp + 3)) {
            show(L"请检查本机设置", L"填写具体的 IPv4。SIP 端口须大于 1023，RTP 基端口须为偶数，SIP 与媒体端口不得重叠。");
            return;
        }
        show(L"正在启动", L"正在建立本机 UDP SIP 端点。");
        try {
            worker_ = std::thread([this, endpoint] { run(endpoint); });
        } catch (...) {
            show(L"启动失败", L"无法创建通话工作线程。");
        }
        updateButtons();
    }

    void submit(int id) {
        const Action action = id == Dial ? Action::Dial : id == Answer ? Action::Answer : Action::Hangup;
        std::string uri;
        if (action == Action::Dial) {
            uri = ascii(field(window_, Destination));
            if (uri.compare(0, 4, "sip:") != 0 || uri.find(' ') != std::string::npos) {
                show(L"请检查对方地址", L"示例  sip:ubuntu@10.129.119.88:5060");
                return;
            }
        }
        {
            const std::lock_guard<std::mutex> lock(commandMutex_);
            commands_.push_back({action, std::move(uri)});
        }
        busy_ = true;
        updateButtons();
        commandReady_.notify_one();
    }

    void apply(const Event& event) {
        const auto& state = event.state;
        std::wstring detail = wide(event.detail);
        if (event.code && !detail.empty()) detail += L"  [" + std::to_wstring(event.code) + L"]";
        if (state == "command_done") {
            busy_ = false;
        } else if (state == "ready") {
            ready_ = true;
            show(L"就绪", L"可以拨号，也可以接听来电。");
        } else if (state == "error") {
            show(ready_ ? L"通话提示" : L"启动失败", detail);
        } else if (state == "incoming" || state == "calling") {
            if (call_ == Call::Idle) {
                callId_ = event.callId;
                call_ = state == "incoming" ? Call::Incoming : Call::Outgoing;
                show(state == "incoming" ? L"收到来电" : L"正在拨号", detail);
            } else if (state == "incoming" && call_ == Call::Incoming && event.callId == callId_ && event.code == 0 && !detail.empty()) {
                show(L"收到来电", detail);
            }
        } else if (event.callId == callId_ && call_ != Call::Idle) {
            if (state == "ringing" && call_ == Call::Outgoing) {
                show(L"对方振铃", detail);
            } else if (state == "connecting") {
                call_ = Call::Connecting;
                show(L"正在接通", detail);
            } else if (state == "connected") {
                call_ = Call::Connected;
                show(L"通话已接通", detail);
            } else if (state == "media_active" && call_ == Call::Connected) {
                show(L"通话已接通", L"音频桥已连接。");
            } else if (state == "ended" || state == "failed") {
                call_ = Call::Idle;
                callId_ = -1;
                show(state == "ended" ? L"通话已结束" : L"通话未接通", detail);
            }
        }
    }

    void post(Event event) {
        {
            const std::lock_guard<std::mutex> lock(eventMutex_);
            events_.push_back(std::move(event));
        }
        PostMessageW(window_, EventMessage, 0, 0);
    }

    static void onVoip(const voip_event* event, void* user) noexcept {
        try {
            static_cast<Phone*>(user)->post({event->state, event->call_id, event->code, event->detail});
        } catch (...) {
            // No C++ exception may cross the module's C callback.
        }
    }

    void run(const Endpoint& endpoint) {
        const auto identity = "sip:b@" + endpoint.ip + ":" + std::to_string(endpoint.sip);
        const voip_config config{identity.c_str(), endpoint.ip.c_str(), endpoint.ip.c_str(),
            endpoint.sip, endpoint.rtp, options_.nullAudio, options_.log.c_str(),
            options_.send.empty() ? nullptr : options_.send.c_str(),
            options_.record.empty() ? nullptr : options_.record.c_str()};
        if (voip_init(&config, onVoip, this) == 0) {
            using namespace std::chrono_literals;
            for (;;) {
                std::deque<Command> pending;
                {
                    std::unique_lock<std::mutex> lock(commandMutex_);
                    commandReady_.wait_for(lock, 15ms, [this] { return stop_ || !commands_.empty(); });
                    if (stop_) break;
                    pending.swap(commands_);
                }
                for (const auto& command : pending) {
                    switch (command.action) {
                    case Action::Dial: voip_dial(command.uri.c_str()); break;
                    case Action::Answer: voip_answer(); break;
                    case Action::Hangup: voip_hangup(); break;
                    }
                    post({"command_done", -1, 0, {}});
                }
                const int result = voip_poll(0);
                if (result < 0) {
                    post({"error", -1, -result, "SIP event handling failed"});
                    break;
                }
            }
            voip_shutdown();
        }
        PostMessageW(window_, WorkerFinished, 0, 0);
    }

    void stopWorker() {
        {
            const std::lock_guard<std::mutex> lock(commandMutex_);
            stop_ = true;
            commands_.clear();
        }
        commandReady_.notify_one();
    }

    HWND window_ = nullptr;
    UINT dpi_ = 96;
    HBRUSH background_ = nullptr;
    HFONT normalFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    const Options options_;
    std::thread worker_;
    std::mutex commandMutex_;
    std::condition_variable commandReady_;
    std::deque<Command> commands_;
    std::mutex eventMutex_;
    std::deque<Event> events_;
    bool stop_ = false;
    bool ready_ = false;
    bool busy_ = false;
    bool closing_ = false;
    Call call_ = Call::Idle;
    int callId_ = -1;
};

LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto phone = reinterpret_cast<Phone*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    switch (message) {
    case WM_NCCREATE:
        phone = static_cast<Phone*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(phone));
        break;
    case WM_CREATE: phone->create(window); return 0;
    case WM_CTLCOLORSTATIC:
        return reinterpret_cast<LRESULT>(phone->paint(reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam)));
    case WM_ERASEBKGND: {
        auto dc = reinterpret_cast<HDC>(wParam);
        RECT client{};
        GetClientRect(window, &client);
        FillRect(dc, &client, phone->paint(dc, window));
        return 1;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED) phone->click(LOWORD(wParam));
        return 0;
    case EventMessage: phone->consumeEvents(); return 0;
    case WorkerFinished: phone->onWorkerFinished(); return 0;
    case WM_CLOSE: phone->close(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware();
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    Phone phone;
    WNDCLASSW cls{};
    cls.lpfnWndProc = windowProcedure;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    cls.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    cls.lpszClassName = L"BSipPhone";
    if (!RegisterClassW(&cls)) return 1;

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const UINT dpi = GetDpiForSystem();
    RECT bounds{0, 0, MulDiv(538, dpi, 96), MulDiv(469, dpi, 96)};
    AdjustWindowRectExForDpi(&bounds, style, FALSE, WS_EX_CONTROLPARENT, dpi);
    HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName, L"SIP Voice · Windows",
                                  style, CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left,
                                  bounds.bottom - bounds.top, nullptr, nullptr, instance, &phone);
    if (!window) return 1;
    ShowWindow(window, show);
    MSG msg{};
    int result;
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}



