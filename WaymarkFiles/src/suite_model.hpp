#pragma once
// How WayFile was started. --profile-backup opens WayFile with Profile backup in front (Waymark Home's "Back up
// customer data"). --toolkit is still accepted from older shortcuts and opens WayFile; the Toolkit page is gone.
enum class EntryMode { Files, ProfileBackup, SelfTest, SystemOverview };
inline bool EntryWord(const wchar_t* value,const wchar_t* expected) {
    unsigned i=0; while (value[i] && expected[i] && value[i]==expected[i]) ++i;
    return value[i]==expected[i];
}
inline EntryMode ParseEntryMode(const wchar_t* command) {
    EntryMode mode=EntryMode::Files;
    bool selfTest=false; unsigned at=0,argument=0;
    while (command[at]) {
        while (command[at]==L' ' || command[at]==L'\t') ++at;
        if (!command[at]) break;
        wchar_t token[32]={}; unsigned used=0; bool quoted=false,overflow=false;
        while (command[at] && (quoted || (command[at]!=L' ' && command[at]!=L'\t'))) {
            wchar_t c=command[at++];
            if (c==L'"') quoted=!quoted;
            else if (used<31) token[used++]=c; else overflow=true;
        }
        if (argument++ && !overflow) {
            if (EntryWord(token,L"--self-test")) selfTest=true;
            else if (EntryWord(token,L"--files") || EntryWord(token,L"--toolkit")) mode=EntryMode::Files;
            else if (EntryWord(token,L"--profile-backup")) mode=EntryMode::ProfileBackup;
            else if (EntryWord(token,L"--system-overview")) mode=EntryMode::SystemOverview;
        }
    }
    return selfTest ? EntryMode::SelfTest : mode;
}
