#include "../src/wayremove_live.hpp"
#include "../src/wayremove_journal_codec.hpp"
#include <cstdio>
#include <cstdlib>

using namespace wayremove;

void check(bool condition, const char* name) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", name);
        std::exit(1);
    }
}

static void reviewSafety() {
    namespace fs = std::filesystem;
    const auto folder = fs::absolute(L"build") /
        (L"WayRemoveReview-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    check(fs::create_directory(folder), "create writable uninstaller fixture folder");
    Command command{(folder / L"fixture.exe").wstring(), L""};
    check(!wayremove_live::reviewExecutable(command), "missing uninstaller cannot be reviewed");
    {
        secure_launch::Handle file(CreateFileW(command.executable.c_str(), GENERIC_WRITE, 0,
            nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        check(bool(file), "create inert uninstaller stand-in");
    }
    // The directory chain may be inaccessible in a restricted test session.
    // Exercise the dialog warning and file sharing separately with an inert leaf.
    auto pin = std::make_shared<secure_launch::Pin>();
    pin->path = command.executable;
    pin->file = secure_launch::pinExecutable(pin->path);
    check(bool(pin->file), "review fixture holds the stand-in");
    check(!wayremove_live::executableWarning(command, pin).empty(), "elevated review warns about a writable folder");
    command.perUser = true;
    check(wayremove_live::executableWarning(command, pin).empty(), "standard-user review omits the elevation warning");
    secure_launch::Handle writer(CreateFileW(command.executable.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, 0, nullptr));
    check(!writer && GetLastError() == ERROR_SHARING_VIOLATION, "reviewed uninstaller denies writes");
    check(!DeleteFileW(command.executable.c_str()) && GetLastError() == ERROR_SHARING_VIOLATION,
        "reviewed uninstaller denies deletion");
    pin.reset();
    check(fs::remove(command.executable) && fs::remove(folder), "review pin releases the test file");
}

// Store apps: the Get-AppxPackage line, names, safe commands, what is hidden or never offered, and no leftover scan.
static void storeApps() {
    StoreLine line;
    check(parseStoreLine(L"Contoso.Notes_2.1.0.0_x64__abc123|0|0|Store|2.1.0.0|C:\\Program Files\\WindowsApps\\Contoso.Notes_2.1.0.0_x64__abc123|CN=Contoso Ltd, O=Contoso Ltd, C=US\r", line), "a Store line parses");
    check(line.full == L"Contoso.Notes_2.1.0.0_x64__abc123" && line.version == L"2.1.0.0" && !line.framework && line.publisher == L"CN=Contoso Ltd, O=Contoso Ltd, C=US", "Store line fields");
    check(!parseStoreLine(L"only|three|fields", line) && !parseStoreLine(L"", line), "a short line is ignored");
    Program app;
    check(storeProgram(line, L"", L"", L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe", app), "a removable Store app is offered");
    check(app.store && app.name == L"Contoso.Notes" && app.publisher == L"Contoso Ltd" && !app.systemComponent && app.source == Source::HKCU, "names fall back to the package and certificate");
    check(app.quietUninstall == L"\"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive -Command \"Remove-AppxPackage -Package 'Contoso.Notes_2.1.0.0_x64__abc123'\"", "removal is Remove-AppxPackage for the package");
    check(storeProgram(line, L" Notes ", L"Contoso", L"", app) && app.name == L"Notes" && app.publisher == L"Contoso" && app.quietUninstall.empty(), "display names win; no PowerShell, no command");
    line.framework = true;
    check(storeProgram(line, L"", L"", L"ps.exe", app) && app.systemComponent && hidden(app), "frameworks show only with system entries");
    line.framework = false; line.signature = L"System";
    check(storeProgram(line, L"", L"", L"ps.exe", app) && app.systemComponent, "system-signed packages are system entries");
    line.signature = L"Store"; line.nonRemovable = true;
    check(!storeProgram(line, L"", L"", L"ps.exe", app), "non-removable packages are not offered");
    line.nonRemovable = false; line.full = L"Bad';Remove-Item C:\\ -Recurse;'";
    check(!storeProgram(line, L"", L"", L"ps.exe", app), "an unsafe package name never reaches a command line");
    check(certificateName(L"O=Only") == L"O=Only" && certificateName(L"CN=Solo") == L"Solo", "certificate names");
    Program target;
    target.name = L"Notes"; target.store = true; target.location = L"C:\\Program Files\\WindowsApps\\X";
    Program desktop;
    desktop.name = L"Notes";
    const auto targets = leftoverTargets({target, desktop});
    check(targets.size() == 1 && !targets[0].store, "a Store app gets no leftover scan");
}

int main() {
    reviewSafety();
    Command store;
    store.store = true;
    static int launchCalls = 0;
    const auto launch = +[](const Command&, bool& completed, wayremove_live::LaunchPin) -> std::wstring {
        ++launchCalls;
        completed = true;
        return L"fixture launcher reached";
    };
    const auto different = +[]() -> wayremove_live::StoreAccount {
        return {L"S-1-5-21-100-200-300-1002", L"S-1-5-21-100-200-300-1001", L"PC\\Administrator"};
    };
    const auto unavailable = +[]() -> wayremove_live::StoreAccount {
        return {L"S-1-5-21-100-200-300-1002", {}, L"PC\\Administrator"};
    };
    for (auto account : {different, unavailable}) {
        bool completed = true;
        const auto result = wayremove_live::runUninstaller(store, completed, {}, account, launch);
        check(launchCalls == 0 && !completed && result == account().blockedReason(),
              "the Store launch entry point blocks a different or unavailable desktop SID");
    }
    const auto matching = +[]() -> wayremove_live::StoreAccount {
        return {L"S-1-5-21-100-200-300-1001", L"S-1-5-21-100-200-300-1001", L"PC\\Technician"};
    };
    bool completed = false;
    check(wayremove_live::runUninstaller(store, completed, {}, matching, launch) == L"fixture launcher reached" &&
          completed && launchCalls == 1,
          "the Store launch entry point reaches the launcher for a verified matching desktop SID");
    storeApps();
    const std::wstring usersDirectory = L"C:\\Users";
    Program atlas;
    atlas.name = L"Atlas";
    atlas.publisher = L"Acme";
    atlas.version = L"1.0";
    atlas.location = L"C:\\Program Files\\Acme\\Atlas";
    atlas.installDate = L"20261202";
    atlas.sizeKB = 2048;
    atlas.key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Atlas";
    atlas.source = Source::HKLM64;
    Program mirror = atlas;
    mirror.source = Source::HKLM32;
    Program user = atlas;
    user.source = Source::HKCU;
    user.location = usersDirectory + L"\\Tech\\AppData\\Local\\Atlas";
    Program update = atlas;
    update.name = L"Atlas hotfix";
    update.key = L"Atlas hotfix";
    update.releaseType = L"Security Update";
    Program system = atlas;
    system.name = L"System dependency";
    system.key = L"System dependency";
    system.systemComponent = true;
    Program minor = atlas;
    minor.name = L"Minor upgrade";
    minor.key = L"Minor upgrade";
    minor.minorUpgrade = true;
    Program child = atlas;
    child.name = L"Child entry";
    child.key = L"Child entry";
    child.parentKey = L"Atlas";
    check(visiblePrograms({mirror, atlas, user, update, system, minor, child, Program{}}, false).size() == 2,
          "default rules and cross-view duplicate");
    check(visiblePrograms({mirror, atlas, user, update, system, minor, child, Program{}}, true).size() == 6,
          "show system and updates but never nameless");
    check(visiblePrograms({mirror, atlas}, false).front().source == Source::HKLM64, "prefer native product row");
    auto renamed = atlas;
    renamed.key += L"-independent";
    check(visiblePrograms({atlas, renamed}, false).size() == 2, "same display name may be separate products");

    const auto quoted = parseCommand(L"\"C:\\Program Files\\Acme\\uninstall.exe\" /remove \"with spaces\"");
    check(quoted.executable == L"C:\\Program Files\\Acme\\uninstall.exe" &&
          quoted.arguments == L"/remove \"with spaces\"", "quoted executable and arguments");
    auto unquoted = parseCommand(L" C:\\Program Files\\Acme\\uninstall.exe /S ");
    check(unquoted.executable == quoted.executable && unquoted.arguments == L"/S", "unquoted executable with spaces");
    const std::wstring code = L"{4F5EABB0-2F77-4901-A840-54FED09C60D8}";
    const auto msi = parseCommand(L"MsiExec.exe /I" + code + L" /passive");
    check(msi.msi && msi.arguments == L"/X " + code + L" /passive", "MSI repair verb changed to removal");
    const auto bareMsi = parseCommand(L"", code);
    check(bareMsi.msi && bareMsi.arguments == L"/X " + code, "MSI entry supplies product code");
    check(parseCommand(L"msiexec.exe /i C:\\package.msi").executable.empty(), "MSI path is not a product code");
    check(parseCommand(L"msiexec.exe /i" + code + L" /x {55555555-5555-5555-5555-555555555555}").executable.empty(),
          "second MSI operation refused");
    check(parseCommand(L"").executable.empty() && parseCommand(L"\"bad.exe /S").executable.empty(), "missing and malformed commands");

    const std::vector<std::wstring> roots{L"C:\\Program Files", L"C:\\Program Files (x86)", L"C:\\ProgramData",
        L"C:\\Windows", usersDirectory, usersDirectory + L"\\Tech", usersDirectory + L"\\Tech\\AppData\\Local"};
    Program other = atlas;
    other.name = L"Orion";
    other.key = L"Other";
    other.location = L"C:\\Program Files\\Acme\\Orion";
    const std::vector<Candidate> candidates{
        {Kind::Folder, atlas.location}, {Kind::Folder, L"c:\\program files\\acme\\atlas"},
        {Kind::Folder, L"C:\\Program Files\\Acme"}, {Kind::Folder, L"C:\\Program Files"},
        {Kind::Folder, L"C:\\Program Files (x86)\\Common Files\\Acme\\Atlas"},
        {Kind::Folder, L"C:\\Windows"}, {Kind::Folder, L"C:\\Windows\\System32\\Acme\\Atlas"},
        {Kind::Folder, usersDirectory + L"\\Tech"}, {Kind::Folder, L"C:\\ProgramData\\Acme\\Atlas"},
        {Kind::Folder, L"C:\\ProgramData\\Acme\\Atlas Viewer"}, {Kind::Folder, L"C:\\ProgramData\\Acme\\..\\Atlas"},
        {Kind::Folder, L"C:\\ProgramData\\Acme\\Atlas:stream"},
        {Kind::RegistryKey, atlas.key, L"", L"", Source::HKLM64},
        {Kind::RegistryKey, L"Software\\Acme\\Atlas", L"", L"", Source::HKCU},
        {Kind::Service, L"AtlasDaemon", atlas.location + L"\\daemon.exe"},
        {Kind::Task, L"\\Acme\\Launch Atlas", atlas.location + L"\\atlas.exe"},
        {Kind::Startup, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", atlas.location + L"\\atlas.exe", L"Atlas"},
        {Kind::Shortcut, usersDirectory + L"\\Tech\\Desktop\\Atlas.lnk", atlas.location + L"\\atlas.exe"},
        {Kind::Association, L"Software\\Classes\\Acme.Atlas", atlas.location + L"\\atlas.exe"},
        {Kind::Service, L"WrongService", atlas.location + L"Plus\\daemon.exe"},
        {Kind::Folder, L"C:\\ProgramData\\Acme\\Atlas", L"", L"", Source::HKCU, true}
    };
    const auto matches = matchLeftovers({atlas}, {atlas, mirror, other}, candidates, roots);
    check(matches.size() == 9, "exact product folders, registration keys and executable-backed candidates only");
    check(matches[0].checked && !matches[1].checked, "exact install path ticked, inferred folder left for review");
    for (const auto& match : matches) check(!match.reason.empty(), "every row explains why it matched");
    for (const auto& match : matches)
        if (match.item.kind == Kind::Startup || match.item.kind == Kind::Shortcut)
            check(match.checked, "startup entries and shortcuts into the install folder start ticked");
        else if (match.item.kind == Kind::Service || match.item.kind == Kind::Task || match.item.kind == Kind::Association)
            check(!match.checked, "services, tasks and file associations stay for the technician to tick");

    Program widget = atlas;
    widget.name = L"Waymark Test Widget";
    widget.publisher = L"Waymark Test Co";
    widget.location = L"C:\\Program Files\\Waymark Test Co\\Test Widget";
    widget.key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WaymarkTestWidget";
    Program widget32 = widget;
    widget32.source = Source::HKLM32;
    Program sibling = widget;
    sibling.name = L"Waymark Other Product";
    sibling.key += L"-other";
    sibling.location = L"C:\\Program Files\\Waymark Test Co\\Other Product";
    const std::vector<std::wstring> dataRoots{L"C:\\ProgramData", usersDirectory + L"\\Tech\\AppData\\Roaming",
        usersDirectory + L"\\Tech\\AppData\\Local", usersDirectory + L"\\Tech\\AppData\\LocalLow"};
    auto widgetRoots = roots;
    widgetRoots.insert(widgetRoots.end(), dataRoots.begin(), dataRoots.end());
    std::vector<Candidate> widgetCandidates{
        {Kind::Folder, widget.location}, {Kind::Folder, L"C:\\Program Files\\Waymark Test Co"},
        {Kind::Folder, sibling.location}, {Kind::Folder, usersDirectory + L"\\Tech\\Test Widget"},
        {Kind::RegistryKey, widget.key, {}, {}, Source::HKLM64},
        {Kind::RegistryKey, widget.key, {}, {}, Source::HKLM32},
        {Kind::RegistryKey, widget.key, {}, {}, Source::HKCU},
        {Kind::RegistryKey, L"Software\\Waymark Test Co"},
        {Kind::RegistryKey, L"Software\\Waymark Test Co\\Other Product"},
        {Kind::RegistryKey, L"Software\\Other Co\\Test Widget"},
        {Kind::RegistryKey, L"Software\\Waymark Test Co\\Test Widget\\Child"}
    };
    for (const auto& root : dataRoots) {
        widgetCandidates.emplace_back(Kind::Folder, root + L"\\Waymark Test Co\\Test Widget");
        widgetCandidates.emplace_back(Kind::Folder, root + L"\\Test Widget");
    }
    for (const auto source : {Source::HKLM64, Source::HKLM32, Source::HKCU}) {
        widgetCandidates.emplace_back(Kind::RegistryKey, L"Software\\Waymark Test Co\\Test Widget", L"", L"", source);
        widgetCandidates.emplace_back(Kind::RegistryKey, L"Software\\Test Widget", L"", L"", source);
    }
    const auto widgetMatches = matchLeftovers({widget}, {widget, widget32, sibling}, widgetCandidates, widgetRoots, dataRoots);
    check(widgetMatches.size() == 17, "widget install folder, both uninstall views, four data roots and three software sources");
    check(widgetMatches.front().checked &&
          std::count_if(widgetMatches.begin(), widgetMatches.end(), [](const Match& match) { return match.checked; }) == 3,
          "registered install path with different leaf and exact uninstall entries start checked");

    Program archive = atlas;
    archive.name = L"7-Zip 24.09 (x64)";
    archive.location.clear();
    const std::vector<Candidate> archiveCandidates{{Kind::Folder, L"C:\\ProgramData\\7-Zip"},
        {Kind::RegistryKey, L"Software\\7-Zip"}, {Kind::RegistryKey, L"Software\\7-Zip 24.09"},
        {Kind::RegistryKey, L"Software\\7-Zip 24.09 (x64)"}, {Kind::RegistryKey, L"Software\\7-Zip Utility"}};
    check(matchLeftovers({archive}, {}, archiveCandidates, widgetRoots, dataRoots).size() == 4,
          "space-delimited version and architecture suffixes leave exact variants");
    archive.publisher = L"Archive Tools Ltd.";
    archive.name = L"Archive Tools Zipper v2.3 (32-bit)";
    check(matchLeftovers({archive}, {}, {{Kind::RegistryKey, L"Software\\Zipper"}}, widgetRoots, dataRoots).size() == 1,
          "multiword publisher prefix and parenthesized architecture");
    archive.name = L"Zipper x86";
    check(matchLeftovers({archive}, {}, {{Kind::RegistryKey, L"Software\\Zipper"}}, widgetRoots, dataRoots).size() == 1,
          "bare architecture suffix");
    archive.name = L"Zipper x64";
    check(matchLeftovers({archive}, {}, {{Kind::RegistryKey, L"Software\\Zipper"}}, widgetRoots, dataRoots).size() == 1,
          "bare x64 suffix");
    archive.name = L"Archive Utility";
    archive.location = L"C:\\Program Files\\Archive Tools\\Zipper";
    check(matchLeftovers({archive}, {}, {{Kind::RegistryKey, L"Software\\Zipper"}}, widgetRoots, dataRoots).size() == 1,
          "install folder leaf is also a product variant");
    Program competitor = archive;
    competitor.name = L"Zipper 2.0";
    competitor.publisher = L"Another Company";
    competitor.location.clear();
    check(matchLeftovers({archive}, {competitor}, {{Kind::RegistryKey, L"Software\\Zipper"}}, widgetRoots, dataRoots).empty(),
          "another product claims the same top-level variant");
    for (const auto* generic : {L"Common", L"Shared", L"Update", L"Temp", L"Microsoft", L"App"}) {
        archive.name = generic;
        archive.location.clear();
        check(matchLeftovers({archive}, {}, {{Kind::RegistryKey, std::wstring(L"Software\\") + generic},
                {Kind::Folder, std::wstring(L"C:\\ProgramData\\") + generic}}, widgetRoots, dataRoots).empty(),
              "bare generic and short names are refused");
    }
    archive.publisher = L"Microsoft";
    archive.name = L"Windows";
    check(matchLeftovers({archive}, {}, {{Kind::RegistryKey, L"Software\\Microsoft\\Windows"},
            {Kind::RegistryKey, L"Software"}}, widgetRoots, dataRoots).empty(), "protected registry namespaces");
    archive.publisher = L"Acme";
    archive.name = L"Update";
    check(matchLeftovers({archive}, {}, {{Kind::RegistryKey, L"Software\\Acme\\Update"}}, widgetRoots, dataRoots).size() == 1,
          "generic product name can match beneath its exact publisher");

    auto dangerous = atlas;
    dangerous.location = L"C:\\Program Files\\Acme";
    check(matchLeftovers({dangerous}, {dangerous, other}, {{Kind::Folder, dangerous.location}}, roots).empty(),
          "publisher folder still holds another product");
    dangerous.location = usersDirectory + L"\\Tech";
    check(matchLeftovers({dangerous}, {dangerous}, {{Kind::Folder, dangerous.location}}, roots).empty(),
          "profile root even when explicitly registered");
    dangerous.location = usersDirectory + L"\\Other";
    check(matchLeftovers({dangerous}, {dangerous}, {{Kind::Folder, dangerous.location}}, roots).empty(),
          "other user profile root even when explicitly registered");
    dangerous.location = L"C:\\Program Files\\Common Files";
    check(matchLeftovers({dangerous}, {dangerous}, {{Kind::Folder, dangerous.location}}, roots).empty(),
          "common files even when explicitly registered");
    check(displaySize(0).empty(), "unreported size stays blank");
    check(displaySize(512) == L"512 KB", "small size remains in KB");
    check(displaySize(5727) == L"5.6 MB", "size in MB");
    check(displaySize(1258291) == L"1.2 GB", "size in GB");
    check(displaySize(1048575) == L"1.0 GB", "rounding carries across units");
    check(displaySize(4294967296ULL) == L"4.0 TB", "total size exceeds one DWORD");
    check(report({L"Removed Atlas", L"Kept Orion"}) ==
          L"Waymark WayRemove report\r\n\r\nRemoved Atlas\r\nKept Orion\r\n", "plain text report");
    const std::vector<std::wstring> fields{L"key", L"tabs\tlines\nname", L"\u03A9", L""};
    const auto encoded = wayremove_journal::encodeFields(fields);
    std::vector<std::wstring> decoded;
    check(wayremove_journal::decodeFields(encoded, decoded) && decoded == fields, "journal record round trip");
    check(!wayremove_journal::decodeFields(encoded.substr(0, encoded.size() - 1), decoded), "truncated journal rejected");
    std::puts("PASS WayRemove core: inventory, commands, conservative matching, report and journal codec");
}

