"""Exercise the released Win32 GUI against the released original PJSUA over UDP."""
import ctypes
from ctypes import wintypes
from datetime import datetime
import json
import math
from pathlib import Path
import re
import struct
import subprocess
import time
import wave

ROOT = Path(__file__).resolve().parents[1]
RELEASE = ROOT / "release"
AUDIO = ROOT / "handoff_A" / "audio"
USER = ctypes.WinDLL("user32", use_last_error=True)
USER.SetProcessDPIAware()
HANDLE = wintypes.HWND
WPARAM = ctypes.c_size_t
LPARAM = ctypes.c_ssize_t
USER.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
USER.FindWindowW.restype = HANDLE
USER.GetWindowThreadProcessId.argtypes = [HANDLE, ctypes.POINTER(wintypes.DWORD)]
USER.GetWindowThreadProcessId.restype = wintypes.DWORD
USER.GetDlgItem.argtypes = [HANDLE, ctypes.c_int]
USER.GetDlgItem.restype = HANDLE
USER.SendMessageW.argtypes = [HANDLE, wintypes.UINT, WPARAM, LPARAM]
USER.SendMessageW.restype = LPARAM
USER.IsWindowEnabled.argtypes = [HANDLE]
USER.GetWindowRect.argtypes = [HANDLE, ctypes.POINTER(wintypes.RECT)]
USER.PrintWindow.argtypes = [HANDLE, wintypes.HDC, wintypes.UINT]

IP, SIP_PORT, RTP_PORT, START, DEST, DIAL, ANSWER, HANGUP, STATUS, DETAIL = range(101, 111)
GUI_SIP, REF_SIP = 15060, 15062
GUI_RTP, REF_RTP = 14200, 14000


def wait_for(predicate, label, timeout=12):
    limit = time.monotonic() + timeout
    while time.monotonic() < limit:
        result = predicate()
        if result:
            return result
        time.sleep(0.075)
    raise TimeoutError(label)


def find_window(process):
    handle = USER.FindWindowW("BSipPhone", None)
    if not handle:
        return None
    pid = wintypes.DWORD()
    USER.GetWindowThreadProcessId(handle, ctypes.byref(pid))
    return handle if pid.value == process.pid else None


def child(window, control):
    handle = USER.GetDlgItem(window, control)
    if not handle:
        raise RuntimeError(f"Missing window control {control}")
    return handle


def put(window, control, text):
    value = ctypes.create_unicode_buffer(text)
    USER.SendMessageW(child(window, control), 0x000C, 0, ctypes.addressof(value))


def read(window, control):
    value = ctypes.create_unicode_buffer(512)
    USER.SendMessageW(child(window, control), 0x000D, len(value), ctypes.addressof(value))
    return value.value


def states(window, expected):
    state = read(window, STATUS)
    return state if state == expected else None


def enabled(window, control):
    return bool(USER.IsWindowEnabled(child(window, control)))


def click(window, control):
    wait_for(lambda: enabled(window, control), f"Button {control} remained disabled")
    USER.SendMessageW(window, 0x0111, control, child(window, control))


def screenshot(window, path):
    from PIL import Image

    gdi = ctypes.WinDLL("gdi32", use_last_error=True)
    for function, args in {
        "CreateCompatibleDC": [wintypes.HDC],
        "CreateCompatibleBitmap": [wintypes.HDC, ctypes.c_int, ctypes.c_int],
        "SelectObject": [wintypes.HDC, wintypes.HANDLE],
        "DeleteObject": [wintypes.HANDLE],
        "DeleteDC": [wintypes.HDC],
        "GetDIBits": [wintypes.HDC, wintypes.HANDLE, wintypes.UINT, wintypes.UINT,
                      ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT],
    }.items():
        getattr(gdi, function).argtypes = args
    gdi.CreateCompatibleDC.restype = wintypes.HDC
    gdi.CreateCompatibleBitmap.restype = wintypes.HANDLE
    gdi.SelectObject.restype = wintypes.HANDLE
    USER.GetDC.argtypes = [HANDLE]
    USER.GetDC.restype = wintypes.HDC
    USER.ReleaseDC.argtypes = [HANDLE, wintypes.HDC]
    rect = wintypes.RECT()
    if not USER.GetWindowRect(window, ctypes.byref(rect)):
        raise ctypes.WinError(ctypes.get_last_error())
    width, height = rect.right - rect.left, rect.bottom - rect.top
    screen = USER.GetDC(None)
    dc = gdi.CreateCompatibleDC(screen)
    bitmap = gdi.CreateCompatibleBitmap(screen, width, height)
    old = gdi.SelectObject(dc, bitmap)
    try:
        if not USER.PrintWindow(window, dc, 2):
            raise ctypes.WinError(ctypes.get_last_error())
        gdi.SelectObject(dc, old)
        raw = ctypes.create_string_buffer(width * height * 4)
        info = ctypes.create_string_buffer(
            struct.pack("<IiiHHIIiiII", 40, width, -height, 1, 32, 0, len(raw), 0, 0, 0, 0)
        )
        if gdi.GetDIBits(dc, bitmap, 0, height, raw, info, 0) != height:
            raise ctypes.WinError(ctypes.get_last_error())
        picture = Image.frombytes("RGB", (width, height), raw.raw, "raw", "BGRX")
        if all(low == high for low, high in picture.getextrema()):
            raise RuntimeError("PrintWindow returned a blank image")
        picture.save(path)
    finally:
        gdi.SelectObject(dc, old)
        gdi.DeleteObject(bitmap)
        gdi.DeleteDC(dc)
        USER.ReleaseDC(None, screen)


def wav_stats(path, wanted, other):
    with wave.open(str(path), "rb") as source:
        frames = source.getnframes()
        rate = source.getframerate()
        assert source.getsampwidth() == 2 and source.getnchannels() == 1, path
        data = struct.unpack(f"<{frames}h", source.readframes(frames))
    rms = math.sqrt(sum(sample * sample for sample in data) / len(data))

    def amplitude(hz):
        step = 2 * math.pi * hz / rate
        scale = 2 * math.cos(step)
        prev, before = 0.0, 0.0
        for sample in data:
            prev, before = sample + scale * prev - before, prev
        return 2 * math.sqrt(max(0, prev * prev + before * before - scale * prev * before)) / len(data)

    received = amplitude(wanted)
    local = amplitude(other)
    assert rms > 250 and received > 100 and received > 5 * local, (path, rms, received, local)
    return {"seconds": round(frames / rate, 3), "rate": rate, "rms": round(rms, 2),
            "remote_hz": wanted, "remote_amplitude": round(received, 2),
            "local_hz": other, "local_amplitude": round(local, 2)}


def log_bytes(path):
    return path.read_bytes() if path.exists() else b""


def run():
    stamp = datetime.now().astimezone()
    evidence = ROOT / "logs" / f"windows-local-{stamp:%Y%m%d-%H%M%S-%f}"
    evidence.mkdir(parents=True)
    gui_sip = evidence / "gui-sip.log"
    ref_sip = evidence / "pjsua-sip.log"
    gui_wav = evidence / "gui-received.wav"
    ref_wav = evidence / "pjsua-received.wav"
    results = {"started": stamp.isoformat(), "scope": "Windows IPv4 loopback, actual SIP/RTP, null audio, synthetic WAV",
               "gui": {"sip": GUI_SIP, "rtp_base": GUI_RTP}, "pjsua": {"sip": REF_SIP, "rtp_base": REF_RTP},
               "event_checks": [], "screenshots": [], "screenshot_errors": []}
    print(evidence, flush=True)
    peer = gui = window = None

    def note(label):
        result = {"check": label, "time": datetime.now().astimezone().isoformat(),
                  "status": read(window, STATUS), "detail": read(window, DETAIL)}
        results["event_checks"].append(result)
        print(label, flush=True)

    def shot(name):
        try:
            screenshot(window, evidence / name)
            results["screenshots"].append(name)
        except Exception as exc:
            results["screenshot_errors"].append(f"{name}: {exc}")

    with (evidence / "pjsua-console.log").open("wb") as output:
        try:
            peer = subprocess.Popen([str(RELEASE / "pjsua.exe"), "--no-color", "--null-audio", "--no-tcp",
                "--bound-addr=127.0.0.1", "--ip-addr=127.0.0.1", f"--local-port={REF_SIP}",
                f"--rtp-port={REF_RTP}", f"--id=sip:ref@127.0.0.1:{REF_SIP}", "--clock-rate=8000",
                f"--play-file={AUDIO / 'tone-440.wav'}", "--auto-play",
                f"--rec-file={ref_wav}", "--auto-rec", f"--log-file={ref_sip}"],
                cwd=str(RELEASE), stdin=subprocess.PIPE, stdout=output, stderr=subprocess.STDOUT,
                creationflags=subprocess.CREATE_NO_WINDOW)
            wait_for(lambda: b"state changed: STARTING --> RUNNING" in log_bytes(ref_sip)
                     or b"state changed: STARTING --> RUNNING" in log_bytes(evidence / "pjsua-console.log"),
                     "Original PJSUA did not enter RUNNING")
            gui = subprocess.Popen([str(RELEASE / "BSipPhone.exe"), "--null-audio", "--log", str(gui_sip),
                "--send-wav", str(AUDIO / "tone-660.wav"), "--record-wav", str(gui_wav)], cwd=str(RELEASE))
            window = wait_for(lambda: find_window(gui), "Released GUI did not create a window")
            assert states(window, "尚未启动") and not any(enabled(window, k) for k in (DIAL, ANSWER, HANGUP))
            shot("01-before-start.png")
            put(window, IP, "127.0.0.1")
            put(window, SIP_PORT, str(GUI_SIP))
            put(window, RTP_PORT, str(GUI_RTP))
            click(window, START)
            wait_for(lambda: states(window, "就绪"), "GUI endpoint did not start")
            assert enabled(window, DIAL) and not enabled(window, ANSWER) and not enabled(window, HANGUP)
            note("Original PJSUA and GUI started from release, GUI idle buttons checked")
            shot("02-ready.png")

            put(window, DEST, "invalid")
            click(window, DIAL)
            wait_for(lambda: states(window, "请检查对方地址"), "No invalid destination notice")
            note("Invalid SIP scheme rejected in GUI")
            put(window, DEST, f"sip:ref@127.0.0.1:{REF_SIP}")
            click(window, DIAL)
            wait_for(lambda: b"INVITE sip:ref@" in log_bytes(ref_sip), "Original PJSUA saw no GUI INVITE")
            assert not enabled(window, ANSWER) and enabled(window, HANGUP)
            peer.stdin.write(b"a\n180\n")
            peer.stdin.flush()
            wait_for(lambda: states(window, "对方振铃"), "GUI did not show peer ringing")
            note("Original PJSUA returned 180; GUI showed peer ringing")
            peer.stdin.write(b"a\n200\n")
            peer.stdin.flush()
            wait_for(lambda: states(window, "通话已接通"), "GUI outbound call not connected")
            note("GUI outbound INVITE, PJSUA answered 200; GUI connected")
            shot("03-outbound-connected.png")
            time.sleep(3)
            click(window, HANGUP)
            wait_for(lambda: states(window, "通话已结束"), "GUI outbound call did not hang up")
            wait_for(lambda: b"Call 0 is DISCONNECTED" in log_bytes(ref_sip) or
                     b"CSeq: " in log_bytes(ref_sip) and b"BYE sip:" in log_bytes(ref_sip), "Remote BYE not confirmed")
            note("GUI Hung up outbound call and returned to idle")

            before = len(log_bytes(gui_sip))
            peer.stdin.write(f"m\nsip:b@127.0.0.1:{GUI_SIP}\n".encode("ascii"))
            peer.stdin.flush()
            wait_for(lambda: states(window, "收到来电"), "GUI did not show incoming call")
            assert enabled(window, ANSWER) and enabled(window, HANGUP) and not enabled(window, DIAL)
            wait_for(lambda: b"180 Ringing" in log_bytes(gui_sip)[before:], "GUI did not send 180")
            note("GUI incoming notice, 180, enabled Answer/Hangup, disabled Dial")
            shot("04-incoming.png")
            click(window, ANSWER)
            wait_for(lambda: states(window, "通话已接通"), "GUI answer did not connect")
            note("GUI answered inbound call and connected")
            shot("05-inbound-connected.png")
            time.sleep(3)
            peer.stdin.write(b"h\n")
            peer.stdin.flush()
            wait_for(lambda: states(window, "通话已结束"), "GUI did not receive remote hangup")
            assert enabled(window, DIAL) and not enabled(window, ANSWER) and not enabled(window, HANGUP)
            note("PJSUA hung up; GUI returned to idle with correct buttons")

            USER.SendMessageW(window, 0x0010, 0, 0)
            assert gui.wait(timeout=15) == 0
            peer.stdin.write(b"q\n")
            peer.stdin.flush()
            assert peer.wait(timeout=15) == 0
            sip = log_bytes(gui_sip)
            call_ids = list(dict.fromkeys(re.findall(rb"(?im)^Call-ID:\s*([^\r\n]+)", sip)))
            assert len(call_ids) == 2 and b"180 Ringing" in sip and b"ACK sip:" in sip and b"BYE sip:" in sip
            results["call_ids"] = [s.decode("ascii") for s in call_ids]
            results["audio"] = {
                "gui-received.wav": wav_stats(gui_wav, 440, 660),
                "pjsua-received.wav": wav_stats(ref_wav, 660, 440),
            }
            results["result"] = "pass"
        except BaseException as exc:
            results["result"] = "fail"
            results["error"] = str(exc)
            if window:
                results["last_status"] = read(window, STATUS)
                results["last_detail"] = read(window, DETAIL)
            raise
        finally:
            if gui is not None and gui.poll() is None:
                if window:
                    USER.SendMessageW(window, 0x0010, 0, 0)
                    try:
                        gui.wait(timeout=8)
                    except subprocess.TimeoutExpired:
                        gui.kill()
                else:
                    gui.kill()
                gui.wait()
            if peer is not None and peer.poll() is None:
                peer.kill()
                peer.wait()
            results["finished"] = datetime.now().astimezone().isoformat()
            (evidence / "results.json").write_text(json.dumps(results, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    run()


