#include <algorithm>
#include <memory>
#include <atomic>
#include <aclapi.h>
#include <sddl.h>
#include <unordered_map>
#include <unordered_set>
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
#include <UIAutomationClient.h>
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
// Hints can only reorder children the indexer has already enumerated.
struct Focus
{
    DWORD drive = 0;
    U64 folder = 0;
    U64 ancestors[64]{}, visible[64]{};
};
Focus requested, focus;
struct Result
{
    U64 bytes = 0, stamp = 0, touched = 0;
    bool valid = false, queued = false, remote = false;
    bool localPending = false, fromIndex = false;
    U64 missed = 0, localStamp = 0;
    bool expired = false;

    void accept(U64 value, U64 now)
    {
        queued = false;
        stamp = now;
        if (value != ~0ULL)
        {
            missed = localStamp = 0;
            fromIndex = valid = true;
            expired = false;
            bytes = value;
            return;
        }
        if (!missed) missed = now;
        // Preserve the last answer across transient misses, then recheck locally.
        if (fromIndex && now - missed >= 10000) fromIndex = false;
        if (valid && !localStamp && now - missed >= 30000)
        {
            valid = false;
            expired = true;
        }
    }
};
struct Job { U64 id; wstring path; bool fallback = false; };
unordered_map<U64, Result> cache;
mutex guard;
deque<Job> jobs;
deque<U64> waiting;
atomic<bool> done = false;
atomic<unsigned> generation = 0;
atomic<DWORD> indexed = 0;
wstring active;
constexpr DWORD skip = FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
bool includeEntry(DWORD attr, DWORD tag)
{
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT)
    {
        if ((tag & ~0xF000u) != IO_REPARSE_TAG_CLOUD)
            return false;
        // File sizes come from the parent enumeration. Never open placeholder data.
        if (!(attr & FILE_ATTRIBUTE_DIRECTORY))
            return true;
    }
    return !(attr & skip);
}
bool vanished(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}
bool directoryInfo(const wstring &path, FILE_ATTRIBUTE_TAG_INFO &info)
{
    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT |
                           FILE_FLAG_OPEN_NO_RECALL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    Handle file(h, CloseHandle);
    return GetFileInformationByHandleEx(h, FileAttributeTagInfo, &info, sizeof(info)) != FALSE;
}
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
        FILE_ATTRIBUTE_TAG_INFO info{};
        if (!directoryInfo(path, info))
        {
            if (vanished(GetLastError()) && path.size() > root.size() + 4)
                continue;
            return false;
        }
        if (!(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !includeEntry(info.FileAttributes, info.ReparseTag))
            return false;
        WIN32_FIND_DATAW data{};
        HANDLE h = FindFirstFileExW((path + L"\\*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                    FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE)
        {
            if (vanished(GetLastError()))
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
            if (!includeEntry(data.dwFileAttributes, data.dwReserved0))
                continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                todo.push_back(path + L"\\" + n);
            else
                total += ((U64)data.nFileSizeHigh << 32) | data.nFileSizeLow;
        } while (FindNextFileW(h, &data));
        DWORD err = GetLastError();
        if (err != ERROR_NO_MORE_FILES && !vanished(err))
            return false;
    }
    return true;
}
void worker()
{
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    while (!done)
    {
        Job task{};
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
        if (task.path.empty())
        {
            Sleep(150);
            continue;
        }
        Result r;
        r.valid = scan(task.path, r.bytes, gen);
        r.stamp = GetTickCount64();
        lock_guard<mutex> l(guard);
        if (gen != generation) continue;
        auto found = cache.find(task.id);
        if (found == cache.end()) continue;
        auto &entry = found->second;
        if (task.fallback)
        {
            entry.localPending = false;
            if (!entry.remote || entry.fromIndex) continue;
            entry.localStamp = r.stamp;
            entry.expired = !r.valid && (entry.valid || entry.expired);
            entry.valid = r.valid;
            entry.bytes = r.bytes;
        }
        else if (!entry.remote)
        {
            r.touched = r.stamp;
            entry = r;
        }
    }
}
void change(const wstring &path)
{
    if (path == active)
        return;
    lock_guard<mutex> l(guard);
    ++generation;
    for (auto &[id, r] : cache) r.localPending = r.queued = false;
    waiting.clear();
    requested = {};
    jobs.clear();
    active = path;
}
wstring filename(IShellItem *item)
{
    PWSTR s = nullptr;
    if (!item || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &s)))
        return {};
    ShellMemory memory(s, CoTaskMemFree);
    return s;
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
struct IndexItem
{
    U64 bytes, epoch;
    wchar_t drive;
    wstring path;
};
unordered_map<U64, IndexItem> indexData;
mutex indexLock;
U64 pathId(wstring path, DWORD serial = 0)
{
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, path.data(), int(path.size()),
                          nullptr, 0, nullptr, nullptr, 0);
    wstring upper(n, 0);
    if (n && LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, path.data(), int(path.size()),
                           upper.data(), n, nullptr, nullptr, 0))
        path.swap(upper);
    return (hash<wstring>{}(path) ^ (U64(serial) * 0x9E3779B97F4A7C15ULL)) | 1ULL;
}
bool localVolume(const wstring &path)
{
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\')
        return false;
    UINT t = GetDriveTypeW(path.substr(0, 3).c_str());
    return t == DRIVE_FIXED || t == DRIVE_REMOVABLE;
}
Focus folderFocus(wstring path, DWORD serial, DWORD drive)
{
    Focus hint{};
    hint.drive = drive;
    hint.folder = pathId(path, serial);
    for (auto &id : hint.ancestors)
    {
        if (path.size() <= 3) break;
        id = pathId(path, serial);
        path.resize(path.find_last_of(L'\\'));
    }
    return hint;
}
struct Node
{
    wstring path;
    U64 sum = 0;
    bool valid = true, started = false, missing = false;
    vector<wstring> children;
    unique_ptr<deque<Node>> paused;
    U64 considered = 0;
    size_t resumeAt = 0;
    bool refreshTree = false;
};
// Use parent metadata for sizes, never traverse links.
bool listNode(Node &node, vector<U64> &buf)
{
    HANDLE h = CreateFileW((L"\\\\?\\" + node.path).c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        node.missing = vanished(GetLastError());
        return false;
    }
    Handle directory(h, CloseHandle);
    FILE_ATTRIBUTE_TAG_INFO info{};
    if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &info, sizeof(info)) ||
        !(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !includeEntry(info.FileAttributes, info.ReparseTag))
    {
        return false;
    }
    while (GetFileInformationByHandleEx(h, FileIdExtdDirectoryInfo, buf.data(), 65536))
    {
        if (done)
        {
            return false;
        }
        auto e = reinterpret_cast<FILE_ID_EXTD_DIR_INFO *>(buf.data());
        for (;;)
        {
            wstring n(e->FileName, e->FileNameLength / sizeof(wchar_t));
            if (n != L"." && n != L".." && includeEntry(e->FileAttributes, e->ReparsePointTag))
            {
                if (e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    node.children.push_back(move(n));
                else
                    node.sum += e->EndOfFile.QuadPart;
            }
            if (!e->NextEntryOffset)
                break;
            e = reinterpret_cast<FILE_ID_EXTD_DIR_INFO *>(reinterpret_cast<BYTE *>(e) + e->NextEntryOffset);
        }
    }
    DWORD err = GetLastError();
    node.missing = vanished(err);
    if (node.missing)
    {
        node.children.clear();
        node.sum = 0;
    }
    return err == ERROR_NO_MORE_FILES;
}
// Passes live in map nodes. An outstanding read pins the OVERLAPPED and buffer until completion.
struct Pass
{
    Focus hint;
    DWORD serial = 0;
    U64 nextPoll = 0;
    U64 finished = 0, epoch = 0;
    deque<Node> stack;
    Handle watch{nullptr, CloseHandle};
    OVERLAPPED io{};
    alignas(DWORD) BYTE events[65536];
    bool overflow = true, full = false;
    unordered_set<U64> pending, dirty;
    vector<wstring> removed;
    unordered_set<U64> incomingTrees, refreshTrees;
    void takeChanges()
    {
        dirty.clear();
        dirty.swap(pending);
        refreshTrees.clear();
        refreshTrees.swap(incomingTrees);
    }

    ~Pass()
    {
        if (watch)
        {
            CancelIoEx(watch.get(), &io);
            DWORD ignored;
            GetOverlappedResult(watch.get(), &io, &ignored, TRUE);
        }
    }
    void poll(const wstring &root)
    {
        bool starting = !watch;
        if (starting)
        {
            if (GetTickCount64() < nextPoll) return;
            nextPoll = GetTickCount64() + 60000;
            HANDLE h = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OVERLAPPED | FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return;
            watch.reset(h);
        }
        else
        {
            DWORD bytes = 0;
            if (!GetOverlappedResult(watch.get(), &io, &bytes, FALSE))
            {
                if (GetLastError() == ERROR_IO_INCOMPLETE)
                    return;
                overflow = true;
                nextPoll = GetTickCount64() + 60000;
                watch.reset();
                return;
            }
            if (!bytes) overflow = true;
            for (DWORD i = 0; i < bytes && !overflow;)
            {
                auto e = reinterpret_cast<FILE_NOTIFY_INFORMATION *>(events + i);
                wstring path = join(root, wstring(e->FileName, e->FileNameLength / sizeof(wchar_t)));
                if (e->Action == FILE_ACTION_REMOVED || e->Action == FILE_ACTION_RENAMED_OLD_NAME)
                {
                    constexpr size_t maxRemoved = 512;
                    if (removed.size() == maxRemoved)
                    {
                        removed.clear();
                        overflow = true;
                        break;
                    }
                    removed.push_back(path);
                }
                // A moved directory may arrive with no notifications for its descendants.
                if (e->Action == FILE_ACTION_ADDED || e->Action == FILE_ACTION_RENAMED_NEW_NAME)
                    incomingTrees.insert(pathId(path, serial));
                while (path.size() > root.size())
                {
                    if (!pending.insert(pathId(path, serial)).second) break;
                    path.resize(path.find_last_of(L'\\'));
                }
                if (pending.size() > 32768) overflow = true;
                if (!e->NextEntryOffset) break;
                i += e->NextEntryOffset;
            }
        }
        io = {};
        if (!ReadDirectoryChangesW(watch.get(), events, sizeof(events), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME |
                                   FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE |
                                   FILE_NOTIFY_CHANGE_ATTRIBUTES, nullptr, &io, nullptr))
        {
            nextPoll = GetTickCount64() + 60000;
            watch.reset();
        }
        else if (starting)
            overflow = true;
    }
};
bool prioritize(Node &node, const Pass &state)
{
    if (!state.hint.folder || node.considered == state.hint.folder || !node.started || node.paused)
        return false;
    node.considered = state.hint.folder;
    auto &ids = state.hint.ancestors;
    // Only search parents on the route from the volume root to the open folder.
    U64 self = pathId(node.path, state.serial);
    if (self == state.hint.folder)
    {
        unordered_set<U64> visible;
        for (auto id : state.hint.visible)
            if (id) visible.insert(id);
        if (visible.empty()) return false;
        auto first = partition(node.children.begin(), node.children.end(), [&](const wstring &child) {
            return !visible.count(pathId(join(node.path, child), state.serial));
        });
        node.resumeAt = size_t(first - node.children.begin());
        return first != node.children.end();
    }
    U64 next = 0;
    for (size_t i = 0; i < _countof(ids) && ids[i]; ++i)
    {
        if ((i + 1 < _countof(ids) && ids[i+1] == self) ||
            (node.path.size() == 3 && (i + 1 == _countof(ids) || !ids[i+1])))
        {
            next = ids[i];
            break;
        }
    }
    if (!next) return false;
    for (auto it = node.children.begin(); it != node.children.end(); ++it)
    {
        if (pathId(join(node.path, *it), state.serial) != next) continue;
        node.resumeAt = node.children.size() - 1;
        iter_swap(it, node.children.end() - 1);
        return true;
    }
    return false;
}
void prioritizePath(Pass &state)
{
    auto &stack = state.stack;
    for (size_t i = 0; i + 1 < stack.size(); ++i)
    {
        if (!prioritize(stack[i], state)) continue;
        // Preserve the interrupted walk, including sums and unvisited siblings.
        auto saved = make_unique<deque<Node>>();
        while (stack.size() > i + 1)
        {
            saved->push_front(move(stack.back()));
            stack.pop_back();
        }
        stack[i].paused = move(saved);
        break;
    }
}
bool step(Pass &state, vector<U64> &buf, U64 &total)
{
    auto &stack = state.stack;
    DWORD serial = state.serial;
    prioritizePath(state);
    U64 until = GetTickCount64() + 45;
    while (!stack.empty() && !done && GetTickCount64() < until)
    {
        auto &node = stack.back();
        if (!node.started)
        {
            node.started = true;
            node.valid = listNode(node, buf);
        }
        prioritize(node, state);
        if (node.paused && node.children.size() == node.resumeAt)
        {
            auto saved = move(node.paused);
            for (auto &item : *saved) stack.push_back(move(item));
            continue;
        }
        if (!node.children.empty())
        {
            auto child = join(node.path, node.children.back());
            node.children.pop_back();
            bool refresh = node.refreshTree;
            if (!state.full && !refresh)
            {
                auto key = pathId(child, serial);
                refresh = state.refreshTrees.count(key) != 0;
                if (!refresh && !state.dirty.count(key))
                {
                    lock_guard<mutex> lock(indexLock);
                    auto it = indexData.find(key);
                    if (it != indexData.end())
                    {
                        node.sum += it->second.bytes;
                        continue;
                    }
                }
            }
            stack.push_back(Node{move(child)});
            stack.back().refreshTree = refresh;
            continue;
        }
        U64 id = pathId(node.path, serial);
        {
            lock_guard<mutex> lock(indexLock);
            if (node.valid)
                indexData[id] = {node.sum, state.epoch, node.path.front(), node.path};
            else
                indexData.erase(id);
        }
        bool valid = node.valid || node.missing;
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
void eraseRemoved(Pass &pass)
{
    if (pass.removed.empty()) return;
    lock_guard<mutex> lock(indexLock);
    for (auto it = indexData.begin(); it != indexData.end();)
    {
        const auto &path = it->second.path;
        bool removed = any_of(pass.removed.begin(), pass.removed.end(), [&](const wstring &root) {
            return path.size() >= root.size() && (path.size() == root.size() || path[root.size()] == L'\\') &&
                CompareStringOrdinal(path.data(), int(root.size()), root.data(), int(root.size()), TRUE) == CSTR_EQUAL;
        });
        if (removed) it = indexData.erase(it);
        else ++it;
    }
    pass.removed.clear();
}
U64 awakeMilliseconds()
{
    ULONGLONG time = 0;
    QueryUnbiasedInterruptTime(&time);
    return time / 10000;
}
void driveWorker()
{
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, nullptr);
    map<wstring, Pass> passes;
    vector<U64> buf(8192);
    U64 check = 0;
    while (!done)
    {
        if (GetTickCount64() >= check)
        {
            DWORD drives = GetLogicalDrives() & selectedDrives;
            for (int i = 0; i < 26 && !done; i++)
            {
                wstring root = L"A:\\";
                root[0] = static_cast<wchar_t>(L'A' + i);
                DWORD serial = 0;
                bool present = (drives & (1u << i)) && localVolume(root) &&
                               GetVolumeInformationW(root.c_str(), nullptr, 0, &serial, nullptr, nullptr, nullptr, 0);
                auto prev = passes.find(root);
                if (prev != passes.end() && (!present || prev->second.serial != serial))
                {
                    passes.erase(prev);
                    lock_guard<mutex> l(indexLock);
                    for (auto it = indexData.begin(); it != indexData.end();)
                        if (it->second.drive == root.front()) it = indexData.erase(it);
                        else ++it;
                }
                if (present) passes[root].serial = serial;
            }
            check = GetTickCount64() + 5000;
        }
        bool busy = false;
        for (auto &[drive, p] : passes)
        {
            if (done) break;
            p.poll(drive);
            U64 now = awakeMilliseconds();
            if (p.stack.empty())
            {
                // Expire only completed passes. Unsupported notifications use a periodic full scan.
                p.full = p.overflow || now - p.finished >= (p.watch ? 21600000ULL : 1800000ULL);
                if (!p.full && p.pending.empty()) continue;
                p.overflow = false;
                if (p.full) p.removed.clear();
                else eraseRemoved(p);
                p.takeChanges();
                if (p.full) ++p.epoch;
                p.stack.push_back(Node{drive});
            }
            busy = true;
            U64 ignored = 0;
            {
                lock_guard<mutex> l(indexLock);
                p.hint = focus.drive == (1u << (drive[0] - L'A')) ? focus : Focus{};
            }
            step(p, buf, ignored);
            if (p.stack.empty() && p.full)
            {
                p.finished = awakeMilliseconds();
                lock_guard<mutex> l(indexLock);
                for (auto it = indexData.begin(); it != indexData.end();)
                    if (it->second.drive == drive.front() && it->second.epoch != p.epoch)
                        it = indexData.erase(it);
                    else ++it;
            }
            Sleep(30);
        }
        if (!busy) Sleep(250);
    }
}
wstring userSid(HANDLE process)
{
    HANDLE raw;
    if (!OpenProcessToken(process, TOKEN_QUERY, &raw)) return {};
    Handle token(raw, CloseHandle);
    DWORD size = 0;
    GetTokenInformation(raw, TokenUser, nullptr, 0, &size);
    vector<BYTE> buffer(size);
    if (!GetTokenInformation(raw, TokenUser, buffer.data(), size, &size)) return {};
    LPWSTR text;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid, &text)) return {};
    wstring result(text);
    LocalFree(text);
    return result;
}
struct Access : SECURITY_ATTRIBUTES
{
    explicit Access(const wstring &sddl) : SECURITY_ATTRIBUTES{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE}
    {
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                                                                 &lpSecurityDescriptor, nullptr))
            lpSecurityDescriptor = nullptr;
    }
    ~Access() { LocalFree(lpSecurityDescriptor); }
};
wstring imagePath(HANDLE process)
{
    wstring path(512, 0);
    while (path.size() <= 32768)
    {
        DWORD len = DWORD(path.size());
        if (QueryFullProcessImageNameW(process, 0, path.data(), &len))
        {
            path.resize(len);
            return path;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) break;
        path.resize(path.size() * 2);
    }
    return {};
}
struct WindowSearch
{
    const wchar_t *name;
    DWORD pid;
    HWND found = nullptr;
    Handle process{nullptr, CloseHandle};
};
BOOL CALLBACK matchWindow(HWND window, LPARAM data)
{
    auto &search = *reinterpret_cast<WindowSearch *>(data);
    DWORD pid = 0;
    wchar_t cls[128];
    if (!GetWindowThreadProcessId(window, &pid) || (search.pid && search.pid != pid) ||
        !GetClassNameW(window, cls, _countof(cls)) || wcscmp(cls, search.name))
        return TRUE;
    Handle peer(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid), CloseHandle);
    if (!peer) return TRUE;
    auto path = imagePath(peer.get());
    if (path.empty() || _wcsicmp(path.c_str(), imagePath(GetCurrentProcess()).c_str()))
        return TRUE;
    search.process = move(peer);
    search.found = window;
    return FALSE;
}
struct Packet
{
    Focus hint;
    DWORD mask, count;
    U64 ids[128], sizes[128];
};
bool receive(HANDLE pipe, Packet &packet)
{
    DWORD bytes = 0;
    for (int i = 0; i < 150 && !done; ++i)
    {
        if (ReadFile(pipe, &packet, sizeof(packet), &bytes, nullptr))
            return bytes == sizeof(packet) && packet.count <= _countof(packet.ids);
        if (GetLastError() != ERROR_NO_DATA) return false;
        Sleep(20);
    }
    return false;
}
bool sendPacket(HANDLE pipe, const Packet &packet)
{
    DWORD bytes = 0;
    return WriteFile(pipe, &packet, sizeof(packet), &bytes, nullptr) && bytes == sizeof(packet);
}
wstring pipeName()
{
    DWORD session;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return {};
    return L"\\\\.\\pipe\\ExplorerFolderBytes." + to_wstring(session);
}
constexpr wchar_t adminAcl[] = L"O:BAD:P(A;;GA;;;BA)(A;;GA;;;SY)";
int assist()
{
    auto sid = userSid(GetCurrentProcess());
    if (sid.empty() || !enableBackup()) return 3;
    // Grant data read/write and mode changes, never FILE_CREATE_PIPE_INSTANCE.
    Access acl(adminAcl + wstring(L"(A;;0x120183;;;") + sid + L")S:(ML;;NW;;;ME)");
    Access marker(adminAcl);
    if (!acl.lpSecurityDescriptor || !marker.lpSecurityDescriptor) return 20;
    // Windows keeps a pipe instance alive until both endpoints have closed.
    // Retry creation, never join an existing server or relax the ACL.
    HANDLE h;
    U64 deadline = GetTickCount64() + 5000;
    for (;;)
    {
        h = CreateNamedPipeW(pipeName().c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS | PIPE_NOWAIT,
                             1, sizeof(Packet), sizeof(Packet), 0, &acl);
        if (h != INVALID_HANDLE_VALUE) break;
        DWORD error = GetLastError();
        if (error != ERROR_ACCESS_DENIED && error != ERROR_PIPE_BUSY) return 21;
        if (GetTickCount64() >= deadline) return 22;
        Sleep(100);
    }
    Handle pipe(h, CloseHandle);
    thread workerThread;
    int status = 0;
    while (!done)
    {
        // In nonblocking mode the first successful call only starts listening.
        if (ConnectNamedPipe(h, nullptr)) continue;
        DWORD error = GetLastError();
        if (error != ERROR_PIPE_CONNECTED)
        {
            if (error == ERROR_NO_DATA) DisconnectNamedPipe(h);
            Sleep(100);
            continue;
        }
        ULONG pid = 0, session = 0;
        DWORD own = 0;
        if (GetNamedPipeClientProcessId(h, &pid) && pid && GetNamedPipeClientSessionId(h, &session) &&
            ProcessIdToSessionId(GetCurrentProcessId(), &own) && session == own)
        {
            WindowSearch peer{windowName, pid};
            EnumWindows(matchWindow, reinterpret_cast<LPARAM>(&peer));
            if (peer.found && userSid(peer.process.get()) == sid)
            {
                Packet packet{};
                Handle ready(nullptr, CloseHandle);
                while (WaitForSingleObject(peer.process.get(), 0) == WAIT_TIMEOUT && receive(h, packet))
                {
                    if (!ready)
                    {
                        HANDLE signal = CreateMutexW(&marker, FALSE, L"Local\\ExplorerFolderBytes.IndexReady");
                        DWORD result = GetLastError();
                        ready.reset(signal);
                        if (!ready || result == ERROR_ALREADY_EXISTS)
                        {
                            done = true;
                            status = ready ? 24 : 23;
                            break;
                        }
                        if (!workerThread.joinable()) workerThread = thread(driveWorker);
                    }
                    packet.mask = selectedDrives;
                    {
                        lock_guard<mutex> lock(indexLock);
                        focus = packet.hint;
                        for (DWORD i = 0; i < packet.count; ++i)
                        {
                            auto it = indexData.find(packet.ids[i]);
                            packet.sizes[i] = it == indexData.end() ? ~0ULL : it->second.bytes;
                        }
                    }
                    if (!sendPacket(h, packet)) break;
                }
            }
        }
        DisconnectNamedPipe(h);
    }
    if (workerThread.joinable()) workerThread.join();
    return status;
}
bool trustedPipe(HANDLE pipe)
{
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr,
                        &descriptor) != ERROR_SUCCESS)
        return false;
    bool trusted = owner && IsWellKnownSid(owner, WinBuiltinAdministratorsSid);
    LocalFree(descriptor);
    return trusted;
}
void exchangeSizes()
{
    DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
    HANDLE h = CreateFileW(pipeName().c_str(), FILE_READ_DATA | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES |
                           READ_CONTROL | SYNCHRONIZE, 0, nullptr, OPEN_EXISTING,
                           SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    Handle pipe(h, CloseHandle);
    if (!trustedPipe(h) || !SetNamedPipeHandleState(h, &mode, nullptr, nullptr)) return;
    while (!done)
    {
        Packet packet{};
        unsigned gen;
        {
            lock_guard<mutex> l(guard);
            gen = generation;
            packet.hint = requested;
            while (packet.count < _countof(packet.ids) && !waiting.empty())
            {
                packet.ids[packet.count++] = waiting.front();
                waiting.pop_front();
            }
        }
        if (!sendPacket(h, packet) || !receive(h, packet)) return;
        {
            lock_guard<mutex> l(guard);
            if (indexed != packet.mask)
            {
                if (indexed != ~0u)
                {
                    ++generation;
                    jobs.clear();
                    waiting.clear();
                    for (auto &[id, r] : cache) r.localPending = r.queued = false;
                }
                indexed = packet.mask;
            }
            if (gen != generation) continue;
            for (DWORD i = 0; i < packet.count; ++i)
            {
                auto it = cache.find(packet.ids[i]);
                if (it == cache.end() || !it->second.remote) continue;
                auto &r = it->second;
                r.accept(packet.sizes[i], GetTickCount64());
            }
        }
        Sleep(packet.count ? 40 : 200);
    }
}
void clientWorker()
{
    U64 deadline = GetTickCount64() + 3000;
    while (!done)
    {
        exchangeSizes();
        if (indexed != 0 && (GetTickCount64() >= deadline || indexed != ~0u))
        {
            lock_guard<mutex> l(guard);
            indexed = 0;
            waiting.clear();
            for (auto &[id, r] : cache)
                if (r.remote) r.queued = false;
        }
        Sleep(350);
    }
}
// GetVisibleItem can scroll Explorer's virtualized list. Read the scrollbar
// without realizing any rows. This estimate only affects scheduling.
ComPtr<IUIAutomation> automation;
ComPtr<IUIAutomationCondition> rowView;

vector<int> visibleRows(HWND view, int count, bool &atTop)
{
    vector<int> rows;
    if (count <= 0) return rows;
    if (!automation)
        CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
    if (automation && !rowView)
    {
        VARIANT cls{};
        cls.vt = VT_BSTR;
        cls.bstrVal = SysAllocString(L"UIItemsView");
        if (cls.bstrVal)
            automation->CreatePropertyCondition(UIA_ClassNamePropertyId, cls, &rowView);
        VariantClear(&cls);
    }
    ComPtr<IUIAutomationElement> root, list;
    ComPtr<IUIAutomationScrollPattern> scroll;
    if (!rowView || FAILED(automation->ElementFromHandle(view, &root)) || !root ||
        FAILED(root->FindFirst(TreeScope_Subtree, rowView.Get(), &list)) || !list ||
        FAILED(list->GetCurrentPatternAs(UIA_ScrollPatternId, IID_PPV_ARGS(&scroll))) || !scroll)
    {
        HWND listWindow = FindWindowExW(view, nullptr, L"SysListView32", nullptr);
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_RANGE | SIF_POS | SIF_PAGE;
        if (listWindow && GetScrollInfo(listWindow, SB_VERT, &info))
            atTop = info.nPos <= info.nMin;
        return rows;
    }
    BOOL scrollable = FALSE;
    if (SUCCEEDED(scroll->get_CurrentVerticallyScrollable(&scrollable)) && !scrollable)
    {
        atTop = true;
        return rows;
    }
    double position = 0, extent = 0;
    if (FAILED(scroll->get_CurrentVerticalScrollPercent(&position)) ||
        FAILED(scroll->get_CurrentVerticalViewSize(&extent)) ||
        !(position >= UIA_ScrollPatternNoScroll && position <= 100 && extent > 0 && extent <= 100))
        return rows;
    atTop = position <= 0.5;
    position = max(0.0, position);
    int page = int(count * (extent / 100));
    int first = int((count - page) * (position / 100));
    for (int i = max(0, first - 2); i < count && i - first < min(100, page) + 3; ++i)
        rows.push_back(i);
    return rows;
}
// Explorer still consumes these view properties for folder size and sorting.
#pragma warning(push)
#pragma warning(disable : 4996)
void update(IFolderView2 *f, HWND h, const wstring &path)
{
    static int start = 0;
    static DWORD lastSerial = 0;
    DWORD serial = 0;
    static HWND lastView = nullptr;
    static int appliedDirection = 0;
    static bool sortPending = false, incomplete = false;
    if (!GetVolumeInformationW(path.substr(0, 3).c_str(), nullptr, 0, &serial, nullptr, nullptr, nullptr, 0))
        return;
    if (serial != lastSerial || active != path || lastView != h)
    {
        if (serial != lastSerial) change(L"");
        lastSerial = serial;
        change(path);
        start = 0;
        lastView = h;
        appliedDirection = 0;
        sortPending = false;
    }
    wchar_t letter = path.front();
    if (letter >= L'a' && letter <= L'z') letter -= 32;
    if (letter < L'A' || letter > L'Z') return;
    DWORD driveBit = 1u << (letter - L'A');
    Focus hint{};
    if (indexed & driveBit) hint = folderFocus(path, serial, driveBit);
    size_t shown = 0;
    int count = 0;
    if (FAILED(f->ItemCount(SVGIO_ALLVIEW, &count)))
        return;
    if (start >= count) start = 0;
    if (!start) incomplete = false;
    bool dirty = false;
    bool atTop = count <= 8;
    auto visible = visibleRows(h, count, atTop);
    auto rows = visible;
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
        if (key.empty() || join(path, key.substr(key.find_last_of(L'\\') + 1)) != key)
            continue;
        DWORD attributes = GetFileAttributesW((L"\\\\?\\" + key).c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | skip)))
        {
            FILE_ATTRIBUTE_TAG_INFO info{};
            if (directoryInfo(L"\\\\?\\" + key, info) && !includeEntry(info.FileAttributes, info.ReparseTag))
                continue;
        }
        U64 id = pathId(key, serial);
        bool priority = binary_search(visible.begin(), visible.end(), row);
        if (priority && shown < _countof(hint.visible)) hint.visible[shown++] = id;
        Result r;
        {
            lock_guard<mutex> l(guard);
            bool remote = (indexed & driveBit) != 0;
            auto &entry = cache[id];
            if (entry.remote != remote)
            {
                entry = {};
                entry.remote = remote;
            }
            U64 now = GetTickCount64();
            entry.touched = now;
            U64 delay = remote ? (entry.valid || entry.localStamp ? 10000 : 800) : (entry.valid ? 120000 : 300000);
            if (!entry.queued && (!entry.stamp || now - entry.stamp >= delay))
            {
                if (remote && waiting.size() < 4096)
                {
                    if (priority) waiting.push_front(id);
                    else waiting.push_back(id);
                    entry.queued = true;
                }
                else if (!remote && jobs.size() < 4096)
                {
                    if (priority) jobs.push_front({id, key});
                    else jobs.push_back({id, key});
                    entry.queued = true;
                }
            }
            // A selected volume may have no index entry for a locally accessible subtree.
            // Keep asking the index while a normal user scan supplies a provisional value.
            if (remote && entry.missed && !entry.fromIndex && !entry.localPending &&
                now - entry.missed >= 1500 && jobs.size() < 4096 &&
                (!entry.localStamp || now - entry.localStamp >= (entry.valid ? 120000 : 300000)))
            {
                if (priority) jobs.push_front({id, key, true});
                else jobs.push_back({id, key, true});
                entry.localPending = true;
            }
            r = entry;
        }
        if (!r.valid && !r.expired)
        {
            if (!(r.remote ? r.localStamp : r.stamp)) incomplete = true;
            continue;
        }
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (FAILED(SHGetIDListFromObject(item.Get(), &pidl)) || !pidl)
            continue;
        ShellMemory memory(pidl, CoTaskMemFree);
        auto p = ILFindLastID(pidl);
        Property old, val;
        f->GetViewProperty(p, PKEY_Size, &old);
        if (r.expired)
        {
            if (old.vt == VT_UI8)
            {
                f->SetViewProperty(p, PKEY_Size, val);
                f->SetViewProperty(p, PKEY_TotalFileSize, val);
                dirty = true;
            }
            continue;
        }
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
                sortPending = dirty = true;
        }
    }
    {
        lock_guard<mutex> l(guard);
        requested = hint;
        if (cache.size() > 16384)
        {
            vector<pair<U64, U64>> oldest;
            for (auto &[id, r] : cache)
                if (!r.queued && !r.localPending) oldest.emplace_back(r.touched, id);
            sort(oldest.begin(), oldest.end());
            for (auto &item : oldest)
            {
                if (cache.size() <= 12288) break;
                cache.erase(item.second);
            }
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
        // Reapplying the sort after each batch makes Explorer scroll to the selection.
        bool configured = nc == 3 && cols[1].direction == dir;
        if (configured) appliedDirection = dir;
        bool complete = start >= count && !incomplete && atTop;
        if ((!configured && appliedDirection != dir) || (sortPending && complete))
        {
            SORTCOLUMN order[] = {{PKEY_Size, dir}, {PKEY_TotalFileSize, dir}, {PKEY_ItemNameDisplay, SORT_ASCENDING}};
            // Explorer ignores an identical sort specification. Only refresh once,
            // after a complete pass and while the user is at the top of the list.
            if (configured && FAILED(f->SetSortColumns(order, 2))) return;
            if (SUCCEEDED(f->SetSortColumns(order, 3)))
            {
                appliedDirection = dir;
                if (complete) sortPending = false;
                start = 0;
            }
        }
    }
    else { appliedDirection = 0; sortPending = false; }
    if (dirty)
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}
#pragma warning(pop)

void views()
{
    wchar_t cls[64]{};
    GetClassName(GetForegroundWindow(), cls, 64);
    if (wcscmp(cls, L"CabinetWClass"))
        return;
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
        if (!IsWindowVisible(h) || GetAncestor(h, GA_ROOT) != GetForegroundWindow())
            continue;
        auto path = filename(dir.Get());
        UINT mode = 0;
        if (FAILED(f->GetCurrentViewMode(&mode)) || mode != FVM_DETAILS || path.size() < 3 || path[1] != L':' ||
            !localVolume(path))
            continue;
        update(f.Get(), h, path);
        return;
    }
    change(L"");
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_DEVICECHANGE)
    {
        change(L"");
        lock_guard<mutex> lock(guard);
        cache.clear();
        return TRUE;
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
            if (*p < L'A' || *p > L'Z' || (selectedDrives & (1u << (*p - L'A'))))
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
        return assist();
    }
    bool loginClient = !wcscmp(cmd, L"/login-client");
    bool local = !wcscmp(cmd, L"/standard") || !wcscmp(cmd, L"/standard-exit");
    if (!loginClient && !local && wcscmp(cmd, L"/exit")) return 5;
    if (FAILED(CoInitialize(nullptr)))
        return 1;
    Apartment apartment;
    struct ReleaseUIAutomation
    {
        ~ReleaseUIAutomation() { rowView.Reset(); automation.Reset(); }
    } releaseUIAutomation;
    const wchar_t *name = local ? L"ExplorerFolderBytes.Standard" : windowName;
    if (!wcscmp(cmd, L"/exit") || !wcscmp(cmd, L"/standard-exit"))
    {
        WindowSearch peer{name, 0};
        EnumWindows(matchWindow, reinterpret_cast<LPARAM>(&peer));
        if (!peer.found) return 0;
        if (!PostMessage(peer.found, WM_CLOSE, 0, 0)) return 1;
        return WaitForSingleObject(peer.process.get(), 15000) == WAIT_OBJECT_0 ? 0 : 1;
    }
    auto sid = userSid(GetCurrentProcess());
    if (sid.empty()) return 10;
    Access acl(L"D:P(A;;GA;;;" + sid + L")(A;;GA;;;SY)" + (loginClient ? L"(A;;RC;;;BA)" : L""));
    if (!acl.lpSecurityDescriptor) return 11;
    // The previous window can disappear before its worker threads release the singleton.
    Handle instance(nullptr, CloseHandle);
    U64 deadline = GetTickCount64() + 3000;
    for (;;)
    {
        HANDLE singleton = CreateMutexW(&acl, FALSE, name);
        DWORD error = GetLastError();
        if (!singleton) return 12;
        instance.reset(singleton);
        if (error != ERROR_ALREADY_EXISTS) break;
        instance.reset();
        if (GetTickCount64() >= deadline) return 13;
        Sleep(100);
    }
    WNDCLASS c{};
    c.lpfnWndProc = proc;
    c.hInstance = inst;
    c.lpszClassName = name;
    if (!RegisterClass(&c)) return 14;
    HWND h = CreateWindow(name, L"", 0, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!h)
        return 15;
    SetErrorMode(SEM_FAILCRITICALERRORS);
    if (!SetTimer(h, 1, 450, nullptr))
        return 16;
    thread ipc;
    if (loginClient)
    {
        indexed = ~0u;
        ipc = thread(clientWorker);
    }
    thread t(worker), second(worker);
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    done = true;
    t.join();
    second.join();
    if (ipc.joinable()) ipc.join();
    return 0;
}
