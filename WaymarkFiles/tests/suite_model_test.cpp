#include "../src/suite_model.hpp"
#include <cassert>
#include <cstdio>
int main() {
    using E=EntryMode;
    assert(ParseEntryMode(L"WaymarkFileManager.exe")==E::Files);
    assert(ParseEntryMode(L"\"C:\\My Tools\\WaymarkFileManager.exe\" --files")==E::Files);
    assert(ParseEntryMode(L"\"C:\\My Tools\\WaymarkFileManager.exe\" --toolkit")==E::Files);
    assert(ParseEntryMode(L"\"C:\\My Tools\\WaymarkFileManager.exe\" --profile-backup")==E::ProfileBackup);
    assert(ParseEntryMode(L"WaymarkFileManager.exe --system-overview")==E::SystemOverview);
    assert(ParseEntryMode(L"\"C:\\--profile-backup\\WaymarkFileManager.exe\"")==E::Files);
    assert(ParseEntryMode(L"\"C:\\--profile-backup.exe\" \"text --self-test\" --files")==E::Files);
    assert(ParseEntryMode(L"app.exe --profile-backup --files")==E::Files);
    assert(ParseEntryMode(L"app.exe --files --profile-backup")==E::ProfileBackup);
    assert(ParseEntryMode(L"app.exe --self-test --profile-backup")==E::SelfTest);
    assert(ParseEntryMode(L"app.exe --self-test-other")==E::Files);
    assert(ParseEntryMode(L"app.exe \"--profile-backup\"")==E::ProfileBackup);
    assert(ParseEntryMode(L"app.exe\t--files\t--self-test")==E::SelfTest);
    assert(ParseEntryMode(L"\"C:\\ş資料\\wayfile.exe\" --profile-backup")==E::ProfileBackup);
    assert(ParseEntryMode(L"")==E::Files);
    std::printf("PASS: WayFile entry routing (files, profile backup, old --toolkit, self-test), quoted/Unicode paths and flag precedence\n");
}
