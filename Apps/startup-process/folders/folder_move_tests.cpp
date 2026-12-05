#include "startup_folder_move.hpp"
#include <cassert>
#include <iostream>

int main() {
    using namespace startup_recovery;
    wchar_t temp[MAX_PATH]{}, name[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH, temp) && GetTempFileNameW(temp, L"wmf", 0, name));
    assert(DeleteFileW(name) && CreateDirectoryW(name, nullptr));
    const std::wstring root(name), active = root + L"\\active", recovery = root + L"\\recovery";
    assert(CreateDirectoryW(active.c_str(), nullptr) && CreateDirectoryW(recovery.c_str(), nullptr));
    auto directory = [](const std::wstring& path) {
        return storage::Handle(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_ADD_FILE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    };
    auto activeDir = directory(active);
    auto recoveryDir = directory(recovery);
    const auto source = active + L"\\test.lnk", saved = recovery + L"\\saved";
    storage::Handle entry(CreateFileW(source.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE,
        FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    assert(entry.value != INVALID_HANDLE_VALUE);
    const char original[] = "synthetic shortcut";
    DWORD count = 0;
    assert(WriteFile(entry.value, original, sizeof(original), &count, nullptr) && count == sizeof(original));
    FileIdentity expected;
    assert(storage::information(entry.value, expected, false).ok);
    auto foreign = expected;
    foreign.id[0] ^= 1;
    const auto move = [&](const FileIdentity& id, const std::wstring& leaf) {
        return startup_folders::renameEntry(entry.value, recoveryDir.value, id, leaf);
    };
    assert(move(foreign, L"saved").code == ERROR_REVISION_MISMATCH);
    for (const auto leaf : {L"..\\test.lnk", L"file:stream", L"CON", L"target|invalid"})
        assert(move(expected, leaf).code == ERROR_INVALID_NAME);
    storage::Handle collision(CreateFileW(saved.c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    assert(collision.close().ok);
    assert(!move(expected, L"saved").ok && GetFileAttributesW(source.c_str()) != INVALID_FILE_ATTRIBUTES);
    assert(DeleteFileW(saved.c_str()));
    const auto moved = move(expected, L"saved"); if (!moved.ok) std::cerr << moved.code << std::endl; assert(moved.ok);
    assert(GetFileAttributesW(source.c_str()) == INVALID_FILE_ATTRIBUTES);
    FileIdentity observed;
    assert(storage::information(entry.value, observed, false).ok && observed == expected);
    assert(startup_folders::renameEntry(entry.value, activeDir.value, expected, L"test.lnk").ok);
    assert(GetFileAttributesW(saved.c_str()) == INVALID_FILE_ATTRIBUTES);
    LARGE_INTEGER beginning{};
    char actual[sizeof(original)]{};
    assert(SetFilePointerEx(entry.value, beginning, nullptr, FILE_BEGIN));
    assert(ReadFile(entry.value, actual, sizeof(actual), &count, nullptr) && count == sizeof(actual));
    assert(std::memcmp(actual, original, sizeof(original)) == 0);
    assert(entry.close().ok && activeDir.close().ok && recoveryDir.close().ok);
    assert(DeleteFileW(source.c_str()) && RemoveDirectoryW(active.c_str()) &&
        RemoveDirectoryW(recovery.c_str()) && RemoveDirectoryW(root.c_str()));
    std::cout << "PASS Startup folder same-volume rename, restore, identity, exact bytes and collision refusal\n";
}
