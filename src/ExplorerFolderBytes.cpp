#include <algorithm>
#include <memory>
#include <atomic>
#include <cstdio>
#include <deque>
#include <exdisp.h>
#include <map>
#include <mutex>
#include <propkey.h>
#include <propvarutil.h>
#include <shlguid.h>
#include <shlobj.h>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
using namespace std;
using U64 = unsigned long long;
using Handle = unique_ptr<void, decltype(&CloseHandle)>;
using Search = unique_ptr<void, decltype(&FindClose)>;
using ShellMemory = unique_ptr<void, decltype(&CoTaskMemFree)>;
struct Apartment { ~Apartment() { CoUninitialize(); } };
struct Property : PROPVARIANT
{
    Property() { PropVariantInit(this); }
    ~Property() { PropVariantClear(this); }
};
DWORD selectedDrives = 0;
struct Result
{
    U64 bytes = 0, stamp = 0;
    bool valid = false, queued = false;
};
map<wstring, Result> cache;
mutex guard;
deque<wstring> jobs;
atomic<bool> done = false;
atomic<unsigned> generation = 0;
wstring active, only;
const DWORD skip = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
wstring join(const wstring &a, const wstring &b)
{
    return a + (a.back() == L'\\' ? L"" : L"\\") + b;
}
bool scan(const wstring &root, U64 &total, unsigned gen)
{
    vector<wstring> todo{L"\\\\?\\" + root};
    while (!todo.empty())
    {
        auto path = move(todo.back());
        todo.pop_back();
        auto a = GetFileAttributesW(path.c_str());
        if (a == INVALID_FILE_ATTRIBUTES || (a & skip) || !(a & FILE_ATTRIBUTE_DIRECTORY))
            return false;
        WIN32_FIND_DATAW data{};
        HANDLE h = FindFirstFileExW((path + L"\\*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                    FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE)
        {
            if (GetLastError() == ERROR_FILE_NOT_FOUND)
                continue;
            return false;
        }
        Search search(h, FindClose);
        do
        {
            if (done || generation != gen)
            {
                return false;
            }
            auto n = data.cFileName;
            if (!wcscmp(n, L".") || !wcscmp(n, L".."))
                continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                todo.push_back(path + L"\\" + n);
            else
                total += ((U64)data.nFileSizeHigh << 32) | data.nFileSizeLow;
        } while (FindNextFileW(h, &data));
        DWORD err = GetLastError();
        if (err != ERROR_NO_MORE_FILES)
            return false;
    }
    return true;
}
void worker()
{
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    while (!done)
    {
        wstring task;
        unsigned gen;
        {
            lock_guard<mutex> l(guard);
            gen = generation;
            if (!jobs.empty())
            {
                task = move(jobs.front());
                jobs.pop_front();
            }
        }
        if (task.empty())
        {
            Sleep(150);
            continue;
        }
        Result r;
        r.valid = scan(task, r.bytes, gen);
        r.stamp = GetTickCount64();
        lock_guard<mutex> l(guard);
        if (gen == generation)
            cache[task] = r;
    }
}
void change(const wstring &path)
{
    if (path == active)
        return;
    lock_guard<mutex> l(guard);
    ++generation;
    cache.clear();
    jobs.clear();
    active = path;
}
wstring filename(IShellItem *item)
{
    PWSTR s = nullptr;
    if (!item || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &s)))
        return {};
    ShellMemory memory(s, CoTaskMemFree);
    wstring path = s;
    return path;
}
bool realDirectory(const wstring &path)
{
    if (path.size() < 3 || path[1] != L':')
        return false;
    DWORD attr = GetFileAttributesW((L"\\\\?\\" + path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) && !(attr & skip);
}
#pragma comment(lib, "advapi32.lib")
const wchar_t *windowName = L"FolderSizesLocal_94D8A921";
bool enableBackup()
{
    HANDLE t;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t))
        return false;
    Handle token(t, CloseHandle);
    TOKEN_PRIVILEGES p{};
    p.PrivilegeCount = 1;
    p.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValue(nullptr, SE_BACKUP_NAME, &p.Privileges[0].Luid) &&
              AdjustTokenPrivileges(t, FALSE, &p, 0, nullptr, nullptr) && GetLastError() == ERROR_SUCCESS;
    return ok;
}
#include <cwctype>
#include <deque>
#include <unordered_map>
struct IndexItem
{
    U64 bytes, stamp;
};
unordered_map<U64, IndexItem> indexData;
mutex indexLock;
U64 pathId(wstring path, DWORD serial = 0)
{
    for (auto &c : path)
        if (c >= L'a' && c <= L'z')
            c -= 32;
    return (hash<wstring>{}(path) ^ (U64(serial) * 0x9E3779B97F4A7C15ULL)) | 1ULL;
}
bool localVolume(const wstring &path)
{
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\')
        return false;
    UINT t = GetDriveTypeW(path.substr(0, 3).c_str());
    return t == DRIVE_FIXED || t == DRIVE_REMOVABLE;
}
struct Node
{
    wstring path;
    U64 sum = 0;
    bool valid = true, started = false;
    vector<wstring> children;
};
// Only enumerate local directory metadata. Do not follow reparse points.
bool listNode(Node &node, vector<U64> &buf)
{
    HANDLE h = CreateFileW((L"\\\\?\\" + node.path).c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    Handle directory(h, CloseHandle);
    FILE_ATTRIBUTE_TAG_INFO info{};
    if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &info, sizeof(info)) ||
        !(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.FileAttributes & skip))
    {
        return false;
    }
    while (GetFileInformationByHandleEx(h, FileIdBothDirectoryInfo, buf.data(), 65536))
    {
        if (done)
        {
            return false;
        }
        auto e = reinterpret_cast<FILE_ID_BOTH_DIR_INFO *>(buf.data());
        for (;;)
        {
            wstring n(e->FileName, e->FileNameLength / sizeof(wchar_t));
            if (n != L"." && n != L".." && !(e->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            {
                if (e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    node.children.push_back(move(n));
                else
                    node.sum += e->EndOfFile.QuadPart;
            }
            if (!e->NextEntryOffset)
                break;
            e = reinterpret_cast<FILE_ID_BOTH_DIR_INFO *>(reinterpret_cast<BYTE *>(e) + e->NextEntryOffset);
        }
    }
    DWORD err = GetLastError();
    return err == ERROR_NO_MORE_FILES || err == ERROR_FILE_NOT_FOUND;
}
struct Pass
{
    DWORD serial = 0;
    U64 finished = 0;
    deque<Node> stack;
};
bool step(Pass &state, vector<U64> &buf, U64 &total)
{
    auto &stack = state.stack;
    DWORD serial = state.serial;
    U64 until = GetTickCount64() + 125;
    while (!stack.empty() && !done && GetTickCount64() < until)
    {
        auto &node = stack.back();
        if (!node.started)
        {
            node.started = true;
            node.valid = listNode(node, buf);
        }
        if (!node.children.empty())
        {
            auto child = join(node.path, node.children.back());
            node.children.pop_back();
            stack.push_back(Node{move(child)});
            continue;
        }
        U64 id = pathId(node.path, serial);
        {
            lock_guard<mutex> lock(indexLock);
            if (node.valid)
                indexData[id] = {node.sum, GetTickCount64()};
            else
                indexData.erase(id);
        }
        bool valid = node.valid;
        U64 size = node.sum;
        stack.pop_back();
        if (stack.empty())
        {
            total = size;
            return valid;
        }
        stack.back().valid &= valid;
        stack.back().sum += size;
    }
    return false;
}
// Yield regularly so a newly attached volume need not wait for a full disk pass.
void driveWorker()
{
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, nullptr);
    map<wstring, Pass> passes;
    vector<U64> buf(8192);
    U64 check = 0, prune = 0;
    while (!done)
    {
        if (GetTickCount64() >= check)
        {
            DWORD drives = GetLogicalDrives() & selectedDrives;
            for (int i = 0; i < 26 && !done; i++)
            {
                wstring root = L"A:\\";
                root[0] += i;
                DWORD serial = 0;
                if (!(drives & (1u << i)) || !localVolume(root) ||
                    !GetVolumeInformationW(root.c_str(), nullptr, 0, &serial, nullptr, nullptr, nullptr, 0))
                {
                    passes.erase(root);
                    continue;
                }
                auto &p = passes[root];
                if (p.serial != serial)
                {
                    p = Pass{};
                    p.serial = serial;
                }
                if (p.stack.empty() && (!p.finished || GetTickCount64() - p.finished >= 1800000))
                    p.stack.push_back(Node{root});
            }
            check = GetTickCount64() + 5000;
        }
        bool busy = false;
        for (auto &[drive, p] : passes)
        {
            if (done || p.stack.empty())
                continue;
            busy = true;
            U64 ignored = 0;
            step(p, buf, ignored);
            if (p.stack.empty())
                p.finished = GetTickCount64();
        }
        if (GetTickCount64() >= prune)
        {
            lock_guard<mutex> l(indexLock);
            U64 now = GetTickCount64();
            for (auto it = indexData.begin(); it != indexData.end();)
                if (now - it->second.stamp > 7200000)
                    it = indexData.erase(it);
                else
                    ++it;
            prune = now + 300000;
        }
        Sleep(busy ? 5 : 150);
    }
}
constexpr UINT ASK = WM_APP + 10, ANSWER = WM_APP + 11;

unordered_map<U64, IndexItem> replies;
deque<U64> waiting;

bool loginClient = false;
int assist(DWORD parent)
{
    HWND h = FindWindow(windowName, nullptr);
    DWORD owner = 0;
    GetWindowThreadProcessId(h, &owner);
    if (!parent || parent != owner)
        return 2;
    HANDLE watch = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent);
    if (!watch)
        return 2;
    Handle process(watch, CloseHandle);
    wchar_t self[MAX_PATH]{}, caller[MAX_PATH]{};
    DWORD len = MAX_PATH;
    if (!GetModuleFileName(nullptr, self, MAX_PATH) || !QueryFullProcessImageName(watch, 0, caller, &len) ||
        _wcsicmp(self, caller))
        return 2;
    if (!enableBackup())
    {
        return 3;
    }
    Handle ready(CreateMutexW(nullptr, FALSE, L"Local\\ExplorerFolderBytes.IndexReady"), CloseHandle);
    if (!ready)
        return 4;
    thread workerThread(driveWorker);
    while (WaitForSingleObject(watch, 100) == WAIT_TIMEOUT && IsWindow(h))
    {
        for (int i = 0; i < 24; i++)
        {
            DWORD_PTR key = 0, reply = 0;
            if (!SendMessageTimeout(h, ASK, 0, 0, SMTO_ABORTIFHUNG, 500, &key) || !key)
                break;
            U64 n = ~0ULL;
            {
                lock_guard<mutex> lock(indexLock);
                auto it = indexData.find(key);
                if (it != indexData.end())
                    n = it->second.bytes;
            }
            SendMessageTimeout(h, ANSWER, key, (LPARAM)n, SMTO_ABORTIFHUNG, 500, &reply);
        }
    }
    done = true;
    workerThread.join();
    return 0;
}
void update(IFolderView2 *f, HWND h, const wstring &path)
{
    static int start = 0;
    static DWORD lastSerial = 0;
    DWORD serial = 0;
    GetVolumeInformationW(path.substr(0, 3).c_str(), nullptr, 0, &serial, nullptr, nullptr, nullptr, 0);
    if (serial != lastSerial)
    {
        change(L"");
        lastSerial = serial;
    }
    if (active != path)
    {
        change(path);
        start = 0;
        waiting.clear();
        replies.clear();
    }
    int count = 0;
    if (FAILED(f->ItemCount(SVGIO_ALLVIEW, &count)))
        return;
    if (start >= count)
        start = 0;
    bool dirty = false;
    bool sortChanged = false;
    vector<int> rows;
    int prev = -1, next = -1;
    if (count > 160)
    {
        for (int n = 0; n < 100; n++)
        {
            if (f->GetVisibleItem(prev, FALSE, &next) != S_OK || next <= prev || next >= count)
                break;
            rows.push_back(next);
            prev = next;
        }
    }
    auto visible = rows;
    int end = start + min(160, count - start);
    for (; start < end; ++start)
        if (!binary_search(visible.begin(), visible.end(), start))
            rows.push_back(start);
    for (int row : rows)
    {
        ComPtr<IShellItem> item;
        if (FAILED(f->GetItem(row, IID_PPV_ARGS(&item))) || !item)
            continue;
        SFGAOF a = 0;
        if (FAILED(item->GetAttributes(SFGAO_FOLDER | SFGAO_FILESYSTEM, &a)) ||
            (a & (SFGAO_FOLDER | SFGAO_FILESYSTEM)) != (SFGAO_FOLDER | SFGAO_FILESYSTEM))
            continue;
        auto key = filename(item.Get());
        if (key.empty() || join(path, key.substr(key.find_last_of(L'\\') + 1)) != key || !realDirectory(key))
            continue;
        Result r;
        {
            lock_guard<mutex> l(guard);
            auto &entry = cache[key];
            if (!entry.queued && (!entry.stamp || GetTickCount64() - entry.stamp > 120000))
            {
                entry.queued = true;
                jobs.push_back(key);
            }
            r = entry;
        }
        if (!r.valid && loginClient)
        {
            U64 id = pathId(key, serial);
            auto &reply = replies[id];
            if (waiting.size() < 4096 &&
                (!reply.stamp || GetTickCount64() - reply.stamp > (reply.bytes == ~0ULL ? 4000 : 30000)))
            {
                if (!reply.stamp)
                    reply.bytes = ~0ULL;
                waiting.push_back(id);
                reply.stamp = GetTickCount64();
            }
            if (reply.stamp && reply.bytes != ~0ULL)
                r = {reply.bytes, 1, true};
        }
        if (!r.stamp || !r.valid)
            continue;
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (FAILED(SHGetIDListFromObject(item.Get(), &pidl)) || !pidl)
            continue;
        ShellMemory memory(pidl, CoTaskMemFree);
        auto p = ILFindLastID(pidl);
        Property old, val;
        f->GetViewProperty(p, PKEY_Size, &old);
        InitPropVariantFromUInt64(r.bytes, &val);
        if (old.vt != val.vt || old.uhVal.QuadPart != r.bytes)
        {
            if (SUCCEEDED(f->SetViewProperty(p, PKEY_Size, val)))
                dirty = true;
        }
        // Size is displayed by Explorer, but its built-in comparator ignores folder sizes.
        Property total;
        f->GetViewProperty(p, PKEY_TotalFileSize, &total);
        if (total.vt != VT_UI8 || total.uhVal.QuadPart != r.bytes)
        {
            if (SUCCEEDED(f->SetViewProperty(p, PKEY_TotalFileSize, val)))
                sortChanged = true;
        }
    }
    // Keep Size as the primary header so Explorer handles both click directions.
    int nc = 0;
    SORTCOLUMN cols[3]{};
    if (SUCCEEDED(f->GetSortColumnCount(&nc)) && nc >= 1 && nc <= 3 && SUCCEEDED(f->GetSortColumns(cols, nc)) &&
        IsEqualPropertyKey(cols[0].propkey, PKEY_Size) &&
        (nc == 1 || IsEqualPropertyKey(cols[1].propkey, PKEY_TotalFileSize)) &&
        (nc < 3 || IsEqualPropertyKey(cols[2].propkey, PKEY_ItemNameDisplay)))
    {
        auto dir = cols[0].direction;
        if (nc == 1 || cols[1].direction != dir || sortChanged)
        {
            SORTCOLUMN order[] = {{PKEY_Size, dir}, {PKEY_TotalFileSize, dir}, {PKEY_ItemNameDisplay, SORT_ASCENDING}};
            f->SetSortColumns(order, nc == 2 && sortChanged ? 3 : 2);
        }
    }
    if (dirty)
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void views()
{
    if (only.empty())
    {
        wchar_t cls[64]{};
        GetClassName(GetForegroundWindow(), cls, 64);
        if (wcscmp(cls, L"CabinetWClass"))
            return;
    }
    ComPtr<IShellWindows> sw;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&sw))))
        return;
    long n = 0;
    sw->get_Count(&n);
    for (long j = 0; j < n; j++)
    {
        VARIANT idx{};
        idx.vt = VT_I4;
        idx.lVal = j;
        ComPtr<IDispatch> d;
        ComPtr<IServiceProvider> sp;
        ComPtr<IShellBrowser> b;
        ComPtr<IShellView> v;
        ComPtr<IFolderView2> f;
        ComPtr<IShellItem> dir;
        if (FAILED(sw->Item(idx, &d)) || !d || FAILED(d.As(&sp)) ||
            FAILED(sp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&b))) || FAILED(b->QueryActiveShellView(&v)) ||
            FAILED(v.As(&f)) || FAILED(f->GetFolder(IID_PPV_ARGS(&dir))))
            continue;
        HWND h = nullptr;
        if (FAILED(v->GetWindow(&h)) || !h)
            continue;
        if (only.empty() && (!IsWindowVisible(h) || GetAncestor(h, GA_ROOT) != GetForegroundWindow()))
            continue;
        auto path = filename(dir.Get());
        if (!only.empty() && only != path)
            continue;
        UINT mode = 0;
        if (FAILED(f->GetCurrentViewMode(&mode)) || mode != FVM_DETAILS || path.size() < 3 || path[1] != L':' ||
            !localVolume(path) || !realDirectory(path))
            continue;
        update(f.Get(), h, path);
        return;
    }
    change(L"");
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == ASK)
    {
        if (waiting.empty())
            return 0;
        auto id = waiting.front();
        waiting.pop_front();
        return (LRESULT)id;
    }
    if (m == ANSWER)
    {
        auto it = replies.find(w);
        if (it != replies.end())
            it->second = {(U64)l, GetTickCount64()};
        return 1;
    }
    if (m == WM_DEVICECHANGE)
    {
        change(L"");
        return TRUE;
    }
    if (m == WM_APP + 2)
    {
        change(L"");
        return 0;
    }
    if (m == WM_TIMER)
    {
        KillTimer(h, 1);
        views();
        SetTimer(h, 1, 650, nullptr);
        return 0;
    }
    if (m == WM_DESTROY)
    {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR cmd, int)
{
    constexpr wchar_t prefix[] = L"/login-index ";
    if (!wcsncmp(cmd, prefix, _countof(prefix) - 1))
    {
        for (auto p = cmd + _countof(prefix) - 1; *p; ++p)
        {
            if (*p < L'A' || *p > L'Z')
                return 5;
            selectedDrives |= 1u << (*p - L'A');
        }
        if (!selectedDrives)
            return 5;
    }
    else if (!wcsncmp(cmd, L"/login-index", 12))
        return 5;
    if (selectedDrives)
    {
        SetErrorMode(SEM_FAILCRITICALERRORS);
        for (int i = 0; i < 600; i++)
        {
            HWND client = FindWindow(windowName, nullptr);
            DWORD pid = 0;
            if (client && GetWindowThreadProcessId(client, &pid) && pid)
            {
                int result = assist(pid);
                if (result != 2)
                    return result;
            }
            Sleep(500);
        }
        return 5;
    }
    loginClient = !wcscmp(cmd, L"/login-client");
    if (FAILED(CoInitialize(nullptr)))
        return 1;
    Apartment apartment;
    bool local = !wcscmp(cmd, L"/standard") || !wcscmp(cmd, L"/standard-exit");
    const wchar_t *name = local ? L"ExplorerFolderBytes.Standard" : windowName;
    if (!wcscmp(cmd, L"/refresh"))
    {
        HWND h = FindWindow(name, nullptr);
        if (h)
            PostMessage(h, WM_APP + 2, 0, 0);
        return 0;
    }
    if (!wcscmp(cmd, L"/exit") || !wcscmp(cmd, L"/standard-exit"))
    {
        HWND h = FindWindow(name, nullptr);
        if (!h)
            return 0;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
        PostMessage(h, WM_CLOSE, 0, 0);
        if (!p)
            return 1;
        Handle process(p, CloseHandle);
        DWORD status = WaitForSingleObject(p, 15000);
        return status == WAIT_OBJECT_0 ? 0 : 1;
    }
    HANDLE singleton = CreateMutex(nullptr, FALSE, name);
    DWORD error = GetLastError();
    Handle instance(singleton, CloseHandle);
    if (!singleton || error == ERROR_ALREADY_EXISTS)
        return 0;
    WNDCLASS c{};
    c.lpfnWndProc = proc;
    c.hInstance = inst;
    c.lpszClassName = name;
    RegisterClass(&c);
    HWND h = CreateWindow(name, L"", 0, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!h)
        return 2;
    SetErrorMode(SEM_FAILCRITICALERRORS);
    if (!SetTimer(h, 1, 450, nullptr))
        return 2;
    thread t(worker);
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    done = true;
    t.join();
    return 0;
}
