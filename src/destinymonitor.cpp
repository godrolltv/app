#include "destinymonitor.h"
#include "launchersettings.h"
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <Windows.h>
#include <TlHelp32.h>
#endif

static QSet<quint32> destinyProcesses() {
    QSet<quint32> pids;
#ifdef Q_OS_WIN
    // No OpenProcess, module enumeration, memory reads, hooks or injection.
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) {
            do {
                if (_wcsicmp(entry.szExeFile, L"destiny2.exe") == 0)
                    pids.insert(entry.th32ProcessID);
            } while (Process32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
    }
    if (!pids.isEmpty()) return pids;
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        // Skip our own windows: reading their captions may send WM_GETTEXT.
        if (pid == GetCurrentProcessId()) return TRUE;
        wchar_t title[512]{};
        if (GetWindowTextW(window, title, 512) > 0 && wcscmp(title, L"Destiny 2") == 0) {
            if (pid) reinterpret_cast<QSet<quint32> *>(context)->insert(pid);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&pids));
#endif
    return pids;
}

static quint32 foregroundProcess() {
#ifdef Q_OS_WIN
    DWORD pid = 0;
    const HWND window = GetForegroundWindow();
    if (window && GetWindowThreadProcessId(window, &pid)) return pid;
#endif
    return 0;
}

DestinyMonitor::DestinyMonitor(std::function<qint64()> browserPid,
                               std::function<quint32()> foregroundPid)
    : m_browserPid(std::move(browserPid)),
      m_foregroundPid(foregroundPid ? std::move(foregroundPid) : foregroundProcess) {
    LauncherSettings settings;
    m_mode = settings.value("shortcutActivationMode",
        settings.value("shortcutsOnlyWhileDestinyRuns", false).toBool() ? 1 : 0).toInt();
    if (m_mode < Always || m_mode > GameFocused) m_mode = Always;
    m_allowLauncherShortcut = settings.value("allowLauncherShortcutOutsideGame", false).toBool();
    m_timer.setInterval(3000);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &DestinyMonitor::refresh);
    m_focusTimer.setInterval(100);
    connect(&m_focusTimer, &QTimer::timeout, this, &DestinyMonitor::checkFocus);
    connect(&m_check, &QFutureWatcherBase::finished, this, [this]() {
        if (m_mode == Always || m_gamePids == m_check.result()) return;
        m_gamePids = m_check.result();
        m_paused = shortcutsPaused();
        emit changed();
    });
    updateTimers();
}

bool DestinyMonitor::supported() const {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

bool DestinyMonitor::shortcutsPaused() const {
    if (!supported() || m_mode == Always) return false;
    if (m_mode == GameRunning) return !running();
#ifdef Q_OS_WIN
    const quint32 pid = m_foregroundPid();
    if (!pid) return true;
    return !m_gamePids.contains(pid) && pid != GetCurrentProcessId()
        && (!m_browserPid || pid != m_browserPid());
#else
    return false;
#endif
}

void DestinyMonitor::checkFocus() {
    const bool paused = shortcutsPaused();
    if (paused == m_paused) return;
    m_paused = paused;
    emit changed();
}

void DestinyMonitor::updateTimers() {
    if (supported() && m_mode != Always) { m_timer.start(); refresh(); }
    else { m_timer.stop(); m_gamePids.clear(); }
    if (supported() && focusedMode()) m_focusTimer.start();
    else m_focusTimer.stop();
    m_paused = shortcutsPaused();
}

void DestinyMonitor::setMode(int mode) {
    if (mode < Always || mode > GameFocused || m_mode == mode) return;
    m_mode = mode;
    LauncherSettings settings;
    settings.setValue("shortcutActivationMode", mode);
    updateTimers();
    emit changed();
}

void DestinyMonitor::setAllowLauncherShortcut(bool allow) {
    if (m_allowLauncherShortcut == allow) return;
    m_allowLauncherShortcut = allow;
    LauncherSettings settings;
    settings.setValue("allowLauncherShortcutOutsideGame", allow);
    emit changed();
}

void DestinyMonitor::refresh() {
    if (!m_check.isRunning()) m_check.setFuture(QtConcurrent::run(destinyProcesses));
}
