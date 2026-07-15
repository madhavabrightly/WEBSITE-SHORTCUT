#include <windows.h>
#include <psapi.h>
#include <uiautomation.h>

#include <algorithm>
#include <chrono>
#include <codecvt>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <locale>
#include <cstdio>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

static const wchar_t *kShortcutDir = L"website_shortcuts";
static const wchar_t *kLogFile = L"watcher-cpp.log";
static const wchar_t *kSeenFile = L"seen_urls_cpp.txt";
static const wchar_t *kPidFile = L"watcher-cpp.pid";

struct Visit {
    std::wstring url;
    std::wstring title;
};

std::wstring exeDir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring full(path);
    size_t slash = full.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : full.substr(0, slash);
}

std::string utf8(const std::wstring &text) {
    std::wstring_convert<std::codecvt_utf8_utf16<wchar_t>> convert;
    return convert.to_bytes(text);
}

std::wstring fromUtf8(const std::string &text) {
    std::wstring_convert<std::codecvt_utf8_utf16<wchar_t>> convert;
    return convert.from_bytes(text);
}

std::wstring envPath(const wchar_t *name) {
    wchar_t buffer[MAX_PATH];
    DWORD size = GetEnvironmentVariableW(name, buffer, MAX_PATH);
    if (size == 0 || size >= MAX_PATH) return L"";
    return buffer;
}

std::wstring nowStamp(bool forFile) {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm localTm{};
    localtime_s(&localTm, &t);
    std::wstringstream ss;
    if (forFile) {
        ss << std::put_time(&localTm, L"%Y-%m-%d_%H-%M-%S");
    } else {
        ss << std::put_time(&localTm, L"%Y-%m-%d %H:%M:%S");
    }
    return ss.str();
}

void logLine(const std::wstring &message) {
    std::wstring path = exeDir() + L"\\" + kLogFile;
    std::ofstream out(path.c_str(), std::ios::app | std::ios::binary);
    out << "[" << utf8(nowStamp(false)) << "] " << utf8(message) << "\n";
}

bool startsWithHttp(const std::wstring &value) {
    std::wstring lower = value;
    std::transform(lower.begin(), lower.end(), lower.begin(), towlower);
    return lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0;
}

bool looksLikeDomain(const std::wstring &value) {
    if (value.find(L' ') != std::wstring::npos) return false;
    if (value.find(L'.') == std::wstring::npos) return false;
    if (value.find(L"\\") != std::wstring::npos) return false;
    if (value.find(L"_") != std::wstring::npos) return false;

    std::wstring host = value;
    size_t scheme = host.find(L"://");
    if (scheme != std::wstring::npos) host = host.substr(scheme + 3);
    size_t slash = host.find_first_of(L"/?#:");
    if (slash != std::wstring::npos) host = host.substr(0, slash);

    size_t dot = host.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == host.size() - 1) return false;
    std::wstring tld = host.substr(dot + 1);
    if (tld.size() < 2 || tld.size() > 24) return false;
    for (wchar_t ch : host) {
        if (!(iswalnum(ch) || ch == L'.' || ch == L'-')) return false;
    }
    for (wchar_t ch : tld) {
        if (!iswalpha(ch)) return false;
    }
    return host.size() > 3;
}

std::wstring normalizeUrl(std::wstring value) {
    while (!value.empty() && iswspace(value.front())) value.erase(value.begin());
    while (!value.empty() && iswspace(value.back())) value.pop_back();
    if (startsWithHttp(value)) return value;
    if (looksLikeDomain(value)) return L"https://" + value;
    return L"";
}

std::wstring sanitizeFilePart(std::wstring text) {
    const std::wstring bad = L"<>:\"/\\|?*";
    for (wchar_t &ch : text) {
        if (ch < 32 || bad.find(ch) != std::wstring::npos) ch = L' ';
    }
    while (text.find(L"  ") != std::wstring::npos) {
        text.replace(text.find(L"  "), 2, L" ");
    }
    while (!text.empty() && (text.front() == L' ' || text.front() == L'.')) text.erase(text.begin());
    while (!text.empty() && (text.back() == L' ' || text.back() == L'.')) text.pop_back();
    if (text.size() > 80) text.resize(80);
    return text.empty() ? L"website" : text;
}

uint64_t fnv1a(const std::wstring &text) {
    uint64_t hash = 1469598103934665603ull;
    for (wchar_t ch : text) {
        hash ^= static_cast<uint64_t>(ch);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::set<std::wstring> loadSeen() {
    std::set<std::wstring> seen;
    std::wstring path = exeDir() + L"\\" + kSeenFile;
    std::ifstream in(path.c_str(), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty()) seen.insert(fromUtf8(line));
    }
    return seen;
}

void appendSeen(const std::wstring &url) {
    std::wstring path = exeDir() + L"\\" + kSeenFile;
    std::ofstream out(path.c_str(), std::ios::app | std::ios::binary);
    out << utf8(url) << "\n";
}

std::wstring findSqliteExe() {
    std::vector<std::wstring> candidates = {
        exeDir() + L"\\sqlite3.exe",
        envPath(L"LOCALAPPDATA") + L"\\Android\\Sdk\\platform-tools\\sqlite3.exe"
    };
    for (const auto &candidate : candidates) {
        if (!candidate.empty() && GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return candidate;
        }
    }

    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, L"sqlite3.exe", nullptr, MAX_PATH, found, nullptr)) {
        return found;
    }
    return L"";
}

std::wstring operaGxHistoryPath() {
    std::wstring appData = envPath(L"APPDATA");
    if (appData.empty()) return L"";
    return appData + L"\\Opera Software\\Opera GX Stable\\Default\\History";
}

std::wstring tempHistoryCopyPath() {
    wchar_t tempPath[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, tempPath)) return exeDir() + L"\\opera_gx_history_copy.sqlite";

    std::wstringstream ss;
    ss << tempPath << L"opera_gx_history_" << GetCurrentProcessId() << L".sqlite";
    return ss.str();
}

std::wstring tempSqlOutputPath() {
    wchar_t tempPath[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, tempPath)) return exeDir() + L"\\opera_gx_history_output.tsv";

    std::wstringstream ss;
    ss << tempPath << L"opera_gx_history_" << GetCurrentProcessId() << L".tsv";
    return ss.str();
}

bool runSqliteToFile(const std::wstring &sqlite, const std::wstring &db, const std::wstring &sql, const std::wstring &output) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outFile = CreateFileW(
        output.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        &sa,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY,
        nullptr
    );
    if (outFile == INVALID_HANDLE_VALUE) return false;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outFile;
    si.hStdError = outFile;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring command = L"\"" + sqlite + L"\" -batch -separator \"\t\" \"" + db + L"\" \"" + sql + L"\"";
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');

    BOOL ok = CreateProcessW(
        nullptr,
        mutableCommand.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        exeDir().c_str(),
        &si,
        &pi
    );

    CloseHandle(outFile);
    if (!ok) return false;

    DWORD wait = WaitForSingleObject(pi.hProcess, 7000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    return wait == WAIT_OBJECT_0 && exitCode == 0;
}

std::vector<Visit> readOperaGxHistory() {
    std::vector<Visit> visits;
    std::wstring history = operaGxHistoryPath();
    std::wstring sqlite = findSqliteExe();
    if (history.empty() || sqlite.empty()) return visits;
    if (GetFileAttributesW(history.c_str()) == INVALID_FILE_ATTRIBUTES) return visits;

    std::wstring tempDb = tempHistoryCopyPath();
    if (!CopyFileW(history.c_str(), tempDb.c_str(), FALSE)) {
        logLine(L"Opera GX history copy failed.");
        return visits;
    }

    std::wstring sql =
        L"select url, replace(ifnull(title,''), char(9), ' '), last_visit_time "
        L"from urls where url like 'http%' order by last_visit_time desc limit 40;";
    std::wstring output = tempSqlOutputPath();
    if (!runSqliteToFile(sqlite, tempDb, sql, output)) {
        DeleteFileW(tempDb.c_str());
        DeleteFileW(output.c_str());
        logLine(L"Could not run sqlite3 for Opera GX history output.");
        return visits;
    }

    std::ifstream in(output.c_str(), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        size_t firstTab = line.find('\t');
        size_t secondTab = firstTab == std::string::npos ? std::string::npos : line.find('\t', firstTab + 1);
        if (firstTab == std::string::npos) continue;

        std::string url = line.substr(0, firstTab);
        std::string title = secondTab == std::string::npos
            ? line.substr(firstTab + 1)
            : line.substr(firstTab + 1, secondTab - firstTab - 1);

        Visit visit{fromUtf8(url), fromUtf8(title)};
        if (!normalizeUrl(visit.url).empty()) visits.push_back(visit);
    }

    DeleteFileW(tempDb.c_str());
    DeleteFileW(output.c_str());
    if (!visits.empty()) {
        logLine(L"Opera GX history scan found " + std::to_wstring(visits.size()) + L" recent URL(s).");
    }
    return visits;
}

std::wstring processNameFromWindow(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return L"";
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return L"";
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    std::wstring name;
    if (QueryFullProcessImageNameW(proc, 0, path, &size)) {
        name = path;
        size_t slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) name = name.substr(slash + 1);
        std::transform(name.begin(), name.end(), name.begin(), towlower);
    }
    CloseHandle(proc);
    return name;
}

bool isSupportedBrowser(const std::wstring &processName) {
    static const std::vector<std::wstring> names = {
        L"chrome.exe", L"msedge.exe", L"brave.exe", L"firefox.exe", L"vivaldi.exe", L"opera.exe", L"opera_gx.exe"
    };
    return std::find(names.begin(), names.end(), processName) != names.end();
}

bool isOperaGxWindow(HWND hwnd, const std::wstring &processName) {
    if (processName != L"opera.exe") return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    bool result = false;
    if (QueryFullProcessImageNameW(proc, 0, path, &size)) {
        std::wstring full(path);
        std::transform(full.begin(), full.end(), full.begin(), towlower);
        result = full.find(L"opera gx") != std::wstring::npos;
    }
    CloseHandle(proc);
    return result;
}

std::wstring getWindowTitle(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return L"website";
    std::wstring title(len, L'\0');
    GetWindowTextW(hwnd, title.data(), len + 1);
    if (title.find(L" - Google Chrome") != std::wstring::npos) title.erase(title.find(L" - Google Chrome"));
    if (title.find(L" - Microsoft Edge") != std::wstring::npos) title.erase(title.find(L" - Microsoft Edge"));
    if (title.find(L" - Brave") != std::wstring::npos) title.erase(title.find(L" - Brave"));
    if (title.find(L" - Mozilla Firefox") != std::wstring::npos) title.erase(title.find(L" - Mozilla Firefox"));
    if (title.find(L" - Opera") != std::wstring::npos) title.erase(title.find(L" - Opera"));
    if (title.find(L" - Opera GX") != std::wstring::npos) title.erase(title.find(L" - Opera GX"));
    return title;
}

std::wstring nameFromElement(IUIAutomationElement *element) {
    if (!element) return L"";
    BSTR raw = nullptr;
    std::wstring name;
    if (SUCCEEDED(element->get_CurrentName(&raw)) && raw) {
        name = raw;
        SysFreeString(raw);
    }
    return name;
}

std::wstring valueFromElement(IUIAutomationElement *element) {
    if (!element) return L"";
    IUIAutomationValuePattern *valuePattern = nullptr;
    HRESULT hr = element->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&valuePattern));
    if (FAILED(hr) || !valuePattern) return L"";
    BSTR raw = nullptr;
    std::wstring value;
    if (SUCCEEDED(valuePattern->get_CurrentValue(&raw)) && raw) {
        value = raw;
        SysFreeString(raw);
    }
    valuePattern->Release();
    return value;
}

std::wstring legacyTextFromElement(IUIAutomationElement *element) {
    if (!element) return L"";
    IUIAutomationLegacyIAccessiblePattern *legacyPattern = nullptr;
    HRESULT hr = element->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId, IID_PPV_ARGS(&legacyPattern));
    if (FAILED(hr) || !legacyPattern) return L"";

    BSTR raw = nullptr;
    std::wstring text;
    if (SUCCEEDED(legacyPattern->get_CurrentValue(&raw)) && raw) {
        text = raw;
        SysFreeString(raw);
    }
    if (text.empty() && SUCCEEDED(legacyPattern->get_CurrentName(&raw)) && raw) {
        text = raw;
        SysFreeString(raw);
    }
    legacyPattern->Release();
    return text;
}

std::wstring bestUrlFromElement(IUIAutomationElement *element) {
    std::wstring candidate = normalizeUrl(valueFromElement(element));
    if (!candidate.empty()) return candidate;

    candidate = normalizeUrl(nameFromElement(element));
    if (!candidate.empty()) return candidate;

    candidate = normalizeUrl(legacyTextFromElement(element));
    if (!candidate.empty()) return candidate;

    return L"";
}

std::wstring findUrlInElements(IUIAutomationElement *root, IUIAutomationCondition *condition) {
    IUIAutomationElementArray *elements = nullptr;
    std::wstring found;
    HRESULT hr = root->FindAll(TreeScope_SubTree, condition, &elements);
    if (SUCCEEDED(hr) && elements) {
        int count = 0;
        elements->get_Length(&count);
        for (int i = 0; i < count && found.empty(); ++i) {
            IUIAutomationElement *element = nullptr;
            if (SUCCEEDED(elements->GetElement(i, &element)) && element) {
                found = bestUrlFromElement(element);
                element->Release();
            }
        }
        elements->Release();
    }
    return found;
}

std::wstring findUrlWithUIAutomation(IUIAutomation *automation, HWND hwnd) {
    IUIAutomationElement *root = nullptr;
    if (FAILED(automation->ElementFromHandle(hwnd, &root)) || !root) return L"";

    VARIANT editType;
    editType.vt = VT_I4;
    editType.lVal = UIA_EditControlTypeId;
    IUIAutomationCondition *condition = nullptr;
    HRESULT hr = automation->CreatePropertyCondition(UIA_ControlTypePropertyId, editType, &condition);
    if (FAILED(hr) || !condition) {
        root->Release();
        return L"";
    }

    std::wstring found = findUrlInElements(root, condition);
    condition->Release();

    if (found.empty()) {
        IUIAutomationCondition *trueCondition = nullptr;
        if (SUCCEEDED(automation->CreateTrueCondition(&trueCondition)) && trueCondition) {
            found = findUrlInElements(root, trueCondition);
            trueCondition->Release();
        }
    }

    root->Release();
    return found;
}

void writeShortcut(const std::wstring &url, const std::wstring &title) {
    CreateDirectoryW((exeDir() + L"\\" + kShortcutDir).c_str(), nullptr);

    std::wstringstream hash;
    hash << std::hex << std::setw(8) << std::setfill(L'0') << (fnv1a(url) & 0xffffffffu);
    std::wstring filename = nowStamp(true) + L" - " + sanitizeFilePart(title) + L" - " + hash.str() + L".url";
    std::wstring path = exeDir() + L"\\" + kShortcutDir + L"\\" + filename;

    std::ofstream out(path.c_str(), std::ios::binary);
    out << "[InternetShortcut]\r\nURL=" << utf8(url) << "\r\n";
    logLine(L"Created shortcut: " + filename);
}

void writePid() {
    std::wstring path = exeDir() + L"\\" + kPidFile;
    std::ofstream out(path.c_str(), std::ios::binary);
    out << GetCurrentProcessId();
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\WebsiteShortcutWatcherCpp");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        logLine(L"C++ website monitor is already running.");
        return 0;
    }

    writePid();
    logLine(L"C++ website monitor started.");

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        logLine(L"COM initialization failed.");
        return 1;
    }

    IUIAutomation *automation = nullptr;
    hr = CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
    if (FAILED(hr) || !automation) {
        logLine(L"Could not start Windows UI Automation.");
        CoUninitialize();
        return 1;
    }

    std::set<std::wstring> seen = loadSeen();
    std::wstring lastUrl;
    auto lastOperaHistoryScan = std::chrono::steady_clock::now() - std::chrono::seconds(30);

    while (true) {
        HWND hwnd = GetForegroundWindow();
        std::wstring processName = processNameFromWindow(hwnd);
        if (isSupportedBrowser(processName)) {
            std::wstring url = findUrlWithUIAutomation(automation, hwnd);
            if (!url.empty() && url != lastUrl && seen.find(url) == seen.end()) {
                std::wstring title = getWindowTitle(hwnd);
                if (isOperaGxWindow(hwnd, processName) && title.find(L"Opera GX") == std::wstring::npos) {
                    title += L" - Opera GX";
                }
                writeShortcut(url, title);
                seen.insert(url);
                appendSeen(url);
                lastUrl = url;
            }
        }

        auto now = std::chrono::steady_clock::now();
        if (now - lastOperaHistoryScan >= std::chrono::seconds(8)) {
            for (const Visit &visit : readOperaGxHistory()) {
                std::wstring url = normalizeUrl(visit.url);
                if (!url.empty() && seen.find(url) == seen.end()) {
                    std::wstring title = visit.title.empty() ? L"Opera GX" : visit.title + L" - Opera GX";
                    writeShortcut(url, title);
                    seen.insert(url);
                    appendSeen(url);
                }
            }
            lastOperaHistoryScan = now;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }

    automation->Release();
    CoUninitialize();
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return 0;
}
