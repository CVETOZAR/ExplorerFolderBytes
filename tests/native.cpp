#include "../src/ExplorerFolderBytes.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

int main()
{
    auto name = L"EfbAudit-" + to_wstring(GetCurrentProcessId()) + L"-" + to_wstring(GetTickCount64());
    auto root = fs::temp_directory_path() / name;
    assert(fs::create_directory(root));
    auto branch = root / L"branch";
    fs::create_directories(branch / L"nested");
    std::ofstream(branch / L"nested" / L"data.bin", std::ios::binary) << "12345";
    // A dangling junction must not invalidate the parent or contribute any bytes.
    auto absent = root / L"absent";
    fs::create_directory(absent);
    auto command = L"cmd.exe /d /c mklink /J \"" + (branch / L"link").wstring() + L"\" \"" + absent.wstring() + L"\"";
    assert(_wsystem(command.c_str()) == 0);
    fs::remove(absent);

    DWORD cloud = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
    assert(includeEntry(cloud, IO_REPARSE_TAG_CLOUD_1));
    assert(!includeEntry(cloud | FILE_ATTRIBUTE_OFFLINE, IO_REPARSE_TAG_CLOUD));
    assert(!includeEntry(cloud, IO_REPARSE_TAG_MOUNT_POINT));

    U64 size = 0;
    assert(scan(root.wstring(), size, generation) && size == 5);
    Pass pass;
    pass.poll(root.wstring());
    assert(pass.watch);
    pass.overflow = false;
    pass.full = true;
    pass.stack.push_back(Node{root.wstring()});
    vector<U64> buffer(8192);
    while (!pass.stack.empty()) step(pass, buffer, size);
    assert(size == 5);
    assert(indexData.count(pathId((branch / L"nested").wstring())) == 1);
    auto relocated = root / L"relocated";
    fs::rename(branch, relocated);
    for (int i = 0; i < 100 && pass.removed.empty(); ++i)
    {
        pass.poll(root.wstring());
        Sleep(10);
    }
    assert(!pass.removed.empty());
    eraseRemoved(pass);
    assert(indexData.count(pathId((branch / L"nested").wstring())) == 0);
    fs::remove(relocated / L"link");
    fs::remove(relocated / L"nested" / L"data.bin");
    fs::remove(relocated / L"nested");
    fs::remove(relocated);
    fs::remove(root);

    auto pipePath = L"\\\\.\\pipe\\" + name;
    Handle server(CreateNamedPipeW(pipePath.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1, 8192, 8192, 0, nullptr), CloseHandle);
    assert(server.get() != INVALID_HANDLE_VALUE);
    Handle client(CreateFileW(pipePath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_EXISTING, 0, nullptr), CloseHandle);
    assert(client.get() != INVALID_HANDLE_VALUE);
    Packet outgoing{}, incoming{};
    outgoing.count = 1;
    outgoing.sizes[0] = 5;
    assert(sendPacket(client.get(), outgoing));
    assert(receive(server.get(), incoming) && incoming.count == 1 && incoming.sizes[0] == 5);
    puts("Directory sizes, reparse filtering, change notifications and IPC framing verified");
}
