#include "destinymonitor.h"
#include "launchersettings.h"
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <Windows.h>
#include <TlHelp32.h>
#endif

bool isDestiny2Running() {
#ifdef Q_OS_WIN
    // No OpenProcess, module enumeration, memory reads, hooks or injection.
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    bool found = false;
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) {
            do {
                if (_wcsicmp(entry.szExeFile, L"destiny2.exe") == 0) {
                    found = true;
                    break;
                }
            } while (Process32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
    }
    if (found) return true;
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        // Skip our own windows: reading their captions may send WM_GETTEXT.
        if (pid == GetCurrentProcessId()) return TRUE;
        wchar_t title[512]{};
        if (GetWindowTextW(window, title, 512) > 0 && wcscmp(title, L"Destiny 2") == 0) {
            *reinterpret_cast<bool *>(context) = true;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
#else
    return false;
#endif
}

DestinyMonitor::DestinyMonitor(QObject *parent) : QObject(parent) {
    LauncherSettings settings;
    m_enabled = settings.value("shortcutsOnlyWhileDestinyRuns", false).toBool();
    m_allowLauncherShortcut = settings.value("allowLauncherShortcutOutsideGame", false).toBool();
    m_timer.setInterval(3000);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &DestinyMonitor::refresh);
    connect(&m_check, &QFutureWatcher<bool>::finished, this, [this]() {
        const bool running = m_check.result();
        if (m_running != running) { m_running = running; emit changed(); }
    });
    if (supported() && m_enabled) { m_timer.start(); refresh(); }
}

bool DestinyMonitor::supported() const {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

void DestinyMonitor::setEnabled(bool enabled) {
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    LauncherSettings settings;
    settings.setValue("shortcutsOnlyWhileDestinyRuns", enabled);
    if (supported() && enabled) { m_running = false; m_timer.start(); refresh(); }
    else m_timer.stop();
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
    if (!m_check.isRunning()) m_check.setFuture(QtConcurrent::run(isDestiny2Running));
}
