"""DPI-aware driver for WinPreview UI tests.

Why this exists: PowerShell 5.1 is DPI-unaware on scaled displays, so synthetic
mouse coordinates get virtualised by 1.25x (or worse) before the app sees them,
and Add-Type/PrintWindow intermittently fails to autoload modules. This module
talks to user32 directly with ctypes, declares per-monitor-v2 awareness up front,
and returns the app's own WM_APP diagnostics so assertions never depend on OCR or
pixel reading.

Usage:
    from ui_driver import WinPreview
    app = WinPreview(exe, file)
    app.resize_dip(430, 700)
    assert app.dock_overflow() == 0
    app.shot("out.bmp")
    app.close()
"""

import ctypes
import ctypes.wintypes as wt
import os
import struct
import subprocess
import time

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)

# LRESULT is 64-bit on x64; ctypes defaults to c_int, which silently truncates
# packed diagnostics such as the 4x16-bit button rects.
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]

WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_LBUTTONDBLCLK = 0x0203
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
WM_APP = 0x8000

# Diagnostics implemented by the app (see app_window.cpp).
DIAG_DOCTYPE = WM_APP + 237
DIAG_ARCHIVE_STATE = WM_APP + 250
DIAG_ARCHIVE_DEPTH = WM_APP + 251
DIAG_ARCHIVE_ROWS = WM_APP + 252
DIAG_ARCHIVE_SEL = WM_APP + 253
DIAG_DOCK = WM_APP + 254
DIAG_DOCK_OVERFLOW = WM_APP + 255


def _enable_dpi_awareness():
    try:
        # DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
        return "per-monitor-v2"
    except Exception:
        pass
    try:
        ctypes.WinDLL("shcore").SetProcessDpiAwareness(2)
        return "per-monitor"
    except Exception:
        try:
            user32.SetProcessDPIAware()
            return "system"
        except Exception:
            return "unaware"


DPI_MODE = _enable_dpi_awareness()


class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class MONITORINFO(ctypes.Structure):
    _fields_ = [("cbSize", wt.DWORD), ("rcMonitor", RECT), ("rcWork", RECT),
                ("dwFlags", wt.DWORD)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", ctypes.c_long), ("biHeight", ctypes.c_long),
                ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wt.DWORD * 3)]


def _class_name(hwnd):
    buf = ctypes.create_unicode_buffer(160)
    user32.GetClassNameW(hwnd, buf, 160)
    return buf.value


def _enum_windows_for(pid):
    """Return the preview window: class-first, any visible window as fallback."""
    found = []
    fallback = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        owner = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            rc = RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(rc))
            if rc.right - rc.left > 120 and rc.bottom - rc.top > 120:
                if _class_name(hwnd) == "WinPreviewMainWindow":
                    found.append(hwnd)
                else:
                    fallback.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    if found:
        return found[0]
    return fallback[0] if fallback else 0


def _window_title(hwnd):
    buf = ctypes.create_unicode_buffer(512)
    user32.GetWindowTextW(hwnd, buf, 512)
    return buf.value


def _foreground(hwnd):
    """Best-effort foreground transfer (the OS blocks it for background apps).

    Attaching to the current foreground thread lifts that restriction, which is
    what makes idle-fade and activation tests reproducible.
    """
    target = user32.GetForegroundWindow()
    if target == hwnd:
        return True
    tid_target = user32.GetWindowThreadProcessId(target, None)
    tid_self = ctypes.windll.kernel32.GetCurrentThreadId()
    attached = False
    if tid_target and tid_target != tid_self:
        attached = bool(user32.AttachThreadInput(tid_self, tid_target, True))
    try:
        user32.BringWindowToTop(hwnd)
        user32.SetForegroundWindow(hwnd)
    finally:
        if attached:
            user32.AttachThreadInput(tid_self, tid_target, False)
    return user32.GetForegroundWindow() == hwnd


class WinPreview:
    def __init__(self, exe, document=None, args=(), timeout=15.0, env=None):
        self.exe = exe
        self.document = document
        self.env = env
        self.proc = None
        self.hwnd = 0
        self.pid = 0
        self._start(args, timeout)

    # -- lifecycle ---------------------------------------------------------
    def _start(self, args, timeout):
        argv = [self.exe]
        if self.document:
            argv.append(self.document)
        argv.extend(args)
        # Suites drive the UI for minutes; a mid-run update check would pop a
        # sheet, take focus and pin the chrome. Callers can opt back in with
        # env={"WINPREVIEW_NO_UPDATE_CHECK": "0"}.
        environment = dict(os.environ)
        environment["WINPREVIEW_NO_UPDATE_CHECK"] = "1"
        if self.env:
            environment.update(self.env)
        self.proc = subprocess.Popen(argv, env=environment)
        self.pid = self.proc.pid
        deadline = time.time() + timeout
        while time.time() < deadline:
            self.hwnd = _enum_windows_for(self.pid)
            if self.hwnd:
                time.sleep(0.6)  # let the first frame paint
                self._ensure_document(environment)
                return
            if self.proc.poll() is not None:
                raise RuntimeError(f"WinPreview exited during start (code {self.proc.returncode})")
            time.sleep(0.15)
        raise RuntimeError("WinPreview window did not appear")

    def _ensure_document(self, environment):
        """The app restores its last folder first; make sure *our* file is open.

        Re-launching the same exe with the same argument is how a user re-opens
        a file: the single-instance path forwards it, so this is safe and does
        not fight the restore.
        """
        if not self.document:
            return
        expected = os.path.basename(self.document).lower()

        def loaded():
            # Titles come from tags for audio and from metadata for some
            # documents, so treat any real file view as loaded; only the
            # "nothing open" and "folder listing" states mean the restore won.
            if expected in _window_title(self.hwnd).lower():
                return True
            doc = user32.SendMessageW(self.hwnd, 0x8000 + 237, wt.WPARAM(0), wt.LPARAM(0))
            return doc not in (0, 9) and bool(_window_title(self.hwnd))

        if loaded():
            return
        # Re-open once through the single-instance path, exactly like a user.
        subprocess.Popen([self.exe, self.document], env=environment)
        deadline = time.time() + 6.0
        while time.time() < deadline:
            time.sleep(0.25)
            if loaded():
                return
        # Not fatal: some suites open a folder or a synthetic document, and the
        # title check is best-effort. Callers that need a specific type assert
        # on the doctype diagnostic instead.

    def close(self):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(3)
            except subprocess.TimeoutExpired:
                self.proc.kill()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # -- geometry ----------------------------------------------------------
    def dpi_scale(self):
        try:
            dpi = user32.GetDpiForWindow(self.hwnd)
        except Exception:
            dpi = 96
        return dpi / 96.0

    def client_size_dip(self):
        rc = RECT()
        user32.GetClientRect(self.hwnd, ctypes.byref(rc))
        scale = self.dpi_scale()
        return ((rc.right - rc.left) / scale, (rc.bottom - rc.top) / scale)

    SWP_NOZORDER = 0x0004
    SWP_NOACTIVATE = 0x0010

    def focus(self):
        """Bring the preview to the foreground; returns whether it succeeded."""
        return _foreground(self.hwnd)

    def resize_dip(self, width, height, tolerance=3.0):
        """Resize the client area, verifying what the window actually took.

        A minimised, maximised or foreground-blocked window silently ignores
        SetWindowPos; every caller then measures 0x0 and fails far from the
        cause. Restore + verify + retry keeps that out of the suites.
        """
        scale = self.dpi_scale()
        want_w, want_h = int(width * scale), int(height * scale)

        # A short display cannot hold every requested size. Clamp the goal to the
        # monitor work area so verification compares against what is physically
        # possible instead of failing a suite that only needs "large".
        mon = user32.MonitorFromWindow(self.hwnd, 2)  # MONITOR_DEFAULTTONEAREST
        mi = MONITORINFO()
        mi.cbSize = ctypes.sizeof(MONITORINFO)
        if mon and user32.GetMonitorInfoW(mon, ctypes.byref(mi)):
            max_w = (mi.rcWork.right - mi.rcWork.left) - 24
            max_h = (mi.rcWork.bottom - mi.rcWork.top) - 48
            want_w = min(want_w, max_w)
            want_h = min(want_h, max_h)
        last = (0.0, 0.0)
        before = self.client_size_dip()
        for _ in range(3):
            if user32.IsIconic(self.hwnd) or user32.IsZoomed(self.hwnd):
                user32.ShowWindow(self.hwnd, 9)          # SW_RESTORE
                time.sleep(0.15)
            # Size the *client* area: adjust for the (custom) frame so callers
            # always measure the DIP size they asked for.
            rc = RECT()
            user32.GetWindowRect(self.hwnd, ctypes.byref(rc))
            frame_w = (rc.right - rc.left) - self.client_size_dip()[0] * scale
            frame_h = (rc.bottom - rc.top) - self.client_size_dip()[1] * scale
            user32.SetWindowPos(self.hwnd, 0, int(rc.left), int(rc.top),
                                int(want_w + frame_w), int(want_h + frame_h),
                                self.SWP_NOZORDER | self.SWP_NOACTIVATE)
            self.repaint()
            last = self.client_size_dip()
            goal_w, goal_h = want_w / scale, want_h / scale
            # Legal clamps: the window has a minimum width, and a short display
            # caps the height. Accept "at least as wide as asked" and "as tall as
            # fits", but never a window with no usable client area (the old
            # failure mode: minimised, everything measured 0x0).
            width_ok = last[0] > 0 and (
                last[0] >= goal_w - tolerance or abs(last[0] - before[0]) < 0.5)
            height_ok = last[1] > 200 and (
                last[1] >= goal_h - tolerance or abs(last[1] - before[1]) < 0.5)
            if width_ok and height_ok:
                return
            if not self.focus():
                time.sleep(0.1)
        raise RuntimeError(
            f"window did not take the requested size: wanted "
            f"{want_w / scale:.0f}x{want_h / scale:.0f} dip "
            f"(asked {width:.0f}x{height:.0f}, screen-clamped), "
            f"got {last[0]:.1f}x{last[1]:.1f} dip (minimised or foreground-locked)")

    def wake(self):
        """Move the pointer inside the window so an auto-hidden dock comes back."""
        scale = self.dpi_scale()
        width, height = self.client_size_dip()
        x, y = int(width * scale / 2), int(height * scale / 2)
        lp = (y << 16) | (x & 0xFFFF)
        self._send(0x0200, 0, lp)  # WM_MOUSEMOVE
        time.sleep(0.3)

    def repaint(self):
        """Force WM_PAINT now; the app parks its animation timer when idle, so a
        resize alone does not guarantee the dock has re-laid-out when we query."""
        RDW_INVALIDATE, RDW_ERASE, RDW_UPDATENOW = 0x0001, 0x0004, 0x0100
        user32.RedrawWindow(self.hwnd, None, None, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW)
        user32.UpdateWindow(self.hwnd)
        time.sleep(0.12)

    # -- input -------------------------------------------------------------
    def _send(self, msg, wparam, lparam):
        return user32.SendMessageW(self.hwnd, msg, wt.WPARAM(wparam), wt.LPARAM(lparam))

    def click(self, x_dip, y_dip):
        scale = self.dpi_scale()
        x, y = int(x_dip * scale), int(y_dip * scale)
        lp = (y << 16) | (x & 0xFFFF)
        self._send(WM_LBUTTONDOWN, 1, lp)
        self._send(WM_LBUTTONUP, 0, lp)
        time.sleep(0.15)

    def double_click(self, x_dip, y_dip):
        scale = self.dpi_scale()
        x, y = int(x_dip * scale), int(y_dip * scale)
        lp = (y << 16) | (x & 0xFFFF)
        self._send(WM_LBUTTONDOWN, 1, lp)
        self._send(WM_LBUTTONUP, 0, lp)
        self._send(WM_LBUTTONDBLCLK, 1, lp)
        self._send(WM_LBUTTONUP, 0, lp)
        time.sleep(0.2)

    def key(self, vk):
        self._send(WM_KEYDOWN, vk, 0)
        self._send(WM_KEYUP, vk, 0)
        time.sleep(0.15)

    # -- diagnostics -------------------------------------------------------
    def query(self, message):
        return self._send(message, 0, 0)

    def dock_tier(self):
        return self.query(DIAG_DOCK) & 0xFF

    def dock_pill_width(self):
        return (self.query(DIAG_DOCK) >> 8) & 0xFFFF

    def dock_overflow(self):
        return self.query(DIAG_DOCK_OVERFLOW)

    def archive_state(self):
        return self.query(DIAG_ARCHIVE_STATE)

    def archive_depth(self):
        return self.query(DIAG_ARCHIVE_DEPTH)

    def archive_rows(self):
        return self.query(DIAG_ARCHIVE_ROWS)

    def archive_selection(self):
        return self.query(DIAG_ARCHIVE_SEL)

    # -- capture -----------------------------------------------------------
    def _save_png(self, path, width, height, raw):
        import zlib

        stride = width * 4
        rows = bytearray()
        for y in range(height):
            row = bytearray(raw[y * stride:(y + 1) * stride])
            # BGRA -> RGBA, forced opaque (screen captures have no alpha).
            row[0::4], row[2::4] = row[2::4], row[0::4]
            row[3::4] = b"\xff" * width
            rows.append(0)  # filter type: none
            rows.extend(row)

        def chunk(tag, data):
            return (struct.pack(">I", len(data)) + tag + data +
                    struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

        png = b"\x89PNG\r\n\x1a\n"
        png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(bytes(rows), 6))
        png += chunk(b"IEND", b"")
        with open(path, "wb") as fh:
            fh.write(png)

    def _capture(self, path, from_screen):
        rc = RECT()
        user32.GetWindowRect(self.hwnd, ctypes.byref(rc))
        w, h = rc.right - rc.left, rc.bottom - rc.top
        if w <= 0 or h <= 0:
            raise RuntimeError("window has no size")

        source = user32.GetDC(None) if from_screen else user32.GetWindowDC(self.hwnd)
        mem = gdi32.CreateCompatibleDC(source)
        bmp = gdi32.CreateCompatibleBitmap(source, w, h)
        gdi32.SelectObject(mem, bmp)
        if from_screen:
            gdi32.BitBlt(mem, 0, 0, w, h, source, rc.left, rc.top, 0x00CC0020 | 0x40000000)
        else:
            user32.PrintWindow(self.hwnd, mem, 2)

        bmi = BITMAPINFO()
        bmi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
        bmi.bmiHeader.biWidth = w
        bmi.bmiHeader.biHeight = -h  # top-down rows
        bmi.bmiHeader.biPlanes = 1
        bmi.bmiHeader.biBitCount = 32
        bmi.bmiHeader.biCompression = 0
        stride = w * 4
        buf = ctypes.create_string_buffer(stride * h)
        gdi32.GetDIBits(mem, bmp, 0, h, buf, ctypes.byref(bmi), 0)

        self._save_png(path, w, h, buf.raw)

        gdi32.DeleteObject(bmp)
        gdi32.DeleteDC(mem)
        user32.ReleaseDC(self.hwnd if not from_screen else 0, source)
        return path

    def shot(self, path):
        """PrintWindow capture saved as PNG (no external imaging libraries)."""
        return self._capture(path, from_screen=False)

    def shot_screen(self, path):
        """Desktop capture of the window rect.

        Composition-based children (WebView2, video surfaces) do not render into
        a PrintWindow DC, so visual checks of those use the screen.
        """
        return self._capture(path, from_screen=True)
