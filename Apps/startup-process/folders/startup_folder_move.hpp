#pragma once
#include "startup_folder_name.hpp"
#include "../recovery/recovery_store.hpp"
#include <cstddef>
#include <cstring>

namespace startup_folders {
// Both directories must stay pinned by the caller throughout the transaction.
// The source handle must have DELETE access and exclude other writers.
inline startup_recovery::Result renameEntry(HANDLE source, HANDLE destination,
    const startup_recovery::FileIdentity& expected, const std::wstring& leaf) {
    using namespace startup_recovery;
    if (leaf.size() > 255 || !safeName(leaf))
        return {false, ERROR_INVALID_NAME, "Invalid Startup entry name"};
    FileIdentity file, directory;
    auto checked = storage::information(source, file, false);
    if (!checked.ok) return checked;
    if (!(file == expected))
        return {false, ERROR_REVISION_MISMATCH, "Startup file identity changed"};
    checked = storage::information(destination, directory, true);
    if (!checked.ok) return checked;
    if (file.volume != directory.volume)
        return {false, ERROR_NOT_SAME_DEVICE, "Startup entry and recovery are on different volumes"};

    const auto pathSize = GetFinalPathNameByHandleW(destination, nullptr, 0, VOLUME_NAME_GUID);
    if (!pathSize) return {false, GetLastError(), "Cannot resolve the pinned Startup destination"};
    if (pathSize > 32767) return {false, ERROR_FILENAME_EXCED_RANGE, "Startup destination is too long"};
    std::wstring path(pathSize, L'\0');
    const auto used = GetFinalPathNameByHandleW(destination, path.data(), pathSize, VOLUME_NAME_GUID);
    if (!used) return {false, GetLastError(), "Cannot read the pinned Startup destination"};
    if (used >= pathSize) return {false, ERROR_RETRY, "Startup destination changed while resolving it"};
    path.resize(used);
    // shortcut: cross-volume and redirected Startup folders need their own copy/recovery contract.
    if (path.rfind(L"\\\\?\\Volume{", 0) != 0)
        return {false, ERROR_NOT_SUPPORTED, "Startup recovery requires a local destination"};
    path = storage::child(path, leaf.c_str());
    if (path.size() > 32767) return {false, ERROR_FILENAME_EXCED_RANGE, "Startup destination is too long"};
    const auto nameBytes = path.size() * sizeof(wchar_t);
    const auto bytes = offsetof(FILE_RENAME_INFO, FileName) + nameBytes + sizeof(wchar_t);
    std::vector<std::max_align_t> buffer((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* rename = new (buffer.data()) FILE_RENAME_INFO{};
    rename->ReplaceIfExists = FALSE;
    rename->FileNameLength = static_cast<DWORD>(nameBytes);
    std::memcpy(reinterpret_cast<BYTE*>(rename) + offsetof(FILE_RENAME_INFO, FileName),
        path.c_str(), nameBytes + sizeof(wchar_t));
    if (!SetFileInformationByHandle(source, FileRenameInfo, rename, static_cast<DWORD>(bytes)))
        return {false, GetLastError(), "Startup entry could not be moved"};
    return {true, 0, nullptr};
}
}
