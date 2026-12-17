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
    check(visiblePrograms({mirror, atlas, user, update, system, minor, child, Program{}}, true).size() == 4,
          "System apps view: only system entries and updates, never nameless");
    {
        Program tool;
        tool.name = L"Atlas Viewer 2.1";
        tool.publisher = L"Atlas Labs";
        tool.version = L"2.1";
        const std::vector<std::wstring> roots{L"C:\\Program Files", L"C:\\Program Files (x86)"};
        check(guessedLocation(tool, {L"C:\\Program Files\\Atlas Labs\\Atlas Viewer\\bin\\viewer.exe"}, roots) ==
              L"C:\\Program Files\\Atlas Labs\\Atlas Viewer", "install folder from the icon path");
        check(guessedLocation(tool, {L"C:\\Program Files\\Atlas Labs\\viewer.exe"}, roots).empty(),
              "publisher folder is never guessed");
        check(guessedLocation(tool, {L"D:\\Tools\\Atlas Viewer\\viewer.exe", L""}, roots).empty(),
              "only below Program Files");
        check(guessedLocation(tool, {L"C:\\Program Files\\Atlas Viewer\\a\\b\\c\\viewer.exe"}, roots).empty(),
              "at most three levels up");
    }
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
    check(quietMsi(bareMsi).arguments == L"/X " + code + L" /qn", "an MSI product without a quiet command gets /qn");
    check(quietMsi(msi).arguments == msi.arguments, "an MSI command that is already quiet or passive is kept");
    check(quietMsi(parseCommand(L"MsiExec.exe /X" + code + L" /quiet")).arguments == L"/X " + code + L" /quiet", "/quiet is kept");
    check(quietMsi(quoted).executable.empty(), "an EXE uninstaller has no quiet MSI form");
    {
        Program trial; trial.name = L"McAfee LiveSafe"; trial.publisher = L"McAfee, LLC";
        check(!unwantedReason(trial).empty(), "a McAfee trial is suggested");
        trial.systemComponent = true;
        check(unwantedReason(trial).empty(), "a hidden entry is never suggested");
        Program norton; norton.name = L"Norton Security"; norton.publisher = L"Gen Digital Inc.";
        check(!unwantedReason(norton).empty(), "Norton from its own publisher is suggested");
        norton.publisher = L"Acme";
        check(unwantedReason(norton).empty(), "a Norton-named product from someone else is not suggested");
        Program bar; bar.name = L"Ask Toolbar";
        check(unwantedReason(bar) == L"Browser toolbar", "a toolbar is suggested");
        for (const auto* name : {L"Dell SupportAssist", L"Lenovo Vantage Service", L"HP Support Assistant", L"Realtek Audio Driver",
                                 L"Mozilla Firefox", L"Dropbox"})
        {
            Program keep; keep.name = name;
            check(unwantedReason(keep).empty(), "makers' tools, drivers and normal programs are not suggested");
        }
        Program game; game.store = true; game.name = L"Candy Crush Saga";
        game.key = L"Store\\king.com.CandyCrushSaga_1.0.0.0_x86__kgqvnymyfvs32";
        check(unwantedReason(game) == L"Preinstalled game", "a King Store game is suggested");
        Program solitaire = game; solitaire.key = L"Store\\Microsoft.MicrosoftSolitaireCollection_4.0.0.0_x64__8wekyb3d8bbwe";
        check(!unwantedReason(solitaire).empty(), "the Solitaire package is suggested");
        solitaire.key = L"Store\\Microsoft.MicrosoftSolitaireCollectionPlus_1.0.0.0_x64__8wekyb3d8bbwe";
        check(unwantedReason(solitaire).empty(), "a Store package name must match exactly unless it is a prefix rule");
        Program named = game; named.key = L"Store\\Contoso.Notes_1.0.0.0_x64__abc"; named.name = L"McAfee Notes";
        check(unwantedReason(named).empty(), "Store apps match on the package, never on the display name");
        Program desktop; desktop.name = L"king.com.CandyCrushSaga";
        check(unwantedReason(desktop).empty(), "Store rules never match a desktop entry");
    }
    {
        check(civilDay(L"20000101") == 10957 && civilDay(L"19700101") == -1 && civilDay(L"20261216") - civilDay(L"20261116") == 30 &&
              civilDay(L"20240301") - civilDay(L"20240228") == 2 && civilDay(L"2026121") == -1 && civilDay(L"20261332") == -1,
              "civil days");
        check(rot13(L"P:\\Cebtenz Svyrf\\Npzr.rkr") == L"C:\\Program Files\\Acme.exe", "UserAssist ROT13");
        check(officeLanguage(L"Microsoft 365 - fr-fr") == L"fr-fr" && officeLanguage(L"Microsoft OneNote - en-us") == L"en-us" &&
              officeLanguage(L"Acme Suite - fr-fr").empty() && officeLanguage(L"Microsoft Teams - Meeting add-in").empty(),
              "Office culture suffixes");
        Facts facts;
        facts.today = civilDay(L"20261216");
        facts.setupDay = civilDay(L"20250310");
        facts.openedKnown = true;
        facts.provisioned = {L"spotifyab.spotifymusic"};
        facts.languages = {L"en"};
        facts.opened = {{L"c:\\program files\\photo tool\\photo.exe", facts.today - 3},
                        {L"spotifyab.spotifymusic_zpdnekdrzrea0!spotify", facts.today - 400}};
        facts.antivirus = {{L"mcafee livesafe", L"expired"}};

        Program oem; oem.name = L"Acme Photo Deluxe"; oem.publisher = L"Acme Media"; oem.installDate = L"20250310";
        oem.location = L"C:\\Program Files\\Acme Photo";
        auto s = signalsFor(oem, facts, {});
        check(s.cameWithPc && s.openedDaysAgo == -1, "installed on the setup day and never opened");
        auto v = judge(oem, s);
        check(v.level == Level::Look && !v.tickable && v.reason == L"Came with the PC and never opened" &&
              v.context.find(L"Came with the PC.") != std::wstring::npos, "came with the PC and unused is worth a look, never ticked");
        Program used = oem; used.location = L"C:\\Program Files\\Photo Tool";
        s = signalsFor(used, facts, {});
        check(s.openedDaysAgo == 3 && judge(used, s).level == Level::None &&
              judge(used, s).context.find(L"Last opened 3 days ago.") != std::wstring::npos, "a program opened this week is fine");
        Program later = oem; later.installDate = L"20260801";
        s = signalsFor(later, facts, {});
        check(!s.cameWithPc && judge(later, s).level == Level::None, "installed later and unused for under 6 months is fine");
        later.installDate = L"20250601";
        check(judge(later, signalsFor(later, facts, {})).level == Level::None,
              "software the owner installed is never called unused without a last-opened date (CLI tools, services)");
        Program noPlace = oem; noPlace.location.clear();
        check(signalsFor(noPlace, facts, {}).openedDaysAgo == -2, "no install folder: last opened unknown, no claim");
        Facts blind = facts; blind.openedKnown = false;
        check(judge(oem, signalsFor(oem, blind, {})).level == Level::None, "without a run history nothing is called unused");
        Program driver = oem; driver.name = L"Realtek Audio Console";
        check(judge(driver, signalsFor(driver, facts, {})).level == Level::None, "drivers are never worth a look");
        Program trial = later; trial.name = L"Acme Studio Trial"; trial.installDate = L"20261210";
        check(judge(trial, signalsFor(trial, facts, {})).reason == L"Trial version", "trial wording");

        Program spotify; spotify.store = true; spotify.name = L"Spotify"; spotify.publisher = L"Spotify AB";
        spotify.key = L"Store\\SpotifyAB.SpotifyMusic_1.0.0.0_x86__zpdnekdrzrea0";
        s = signalsFor(spotify, facts, {});
        check(s.cameWithPc && s.openedDaysAgo == 400 && judge(spotify, s).reason == L"Not opened for over a year",
              "a provisioned Store app matched by package family");
        Program photos = spotify; photos.name = L"Photos"; photos.publisher = L"Microsoft Corporation";
        photos.key = L"Store\\Microsoft.Windows.Photos_1.0.0.0_x64__8wekyb3d8bbwe";
        check(judge(photos, signalsFor(photos, facts, {})).level == Level::None, "Microsoft's own Store apps are never worth a look");

        Program av; av.name = L"McAfee LiveSafe";
        check(judge(av, signalsFor(av, facts, {})).tickable, "a rule match is ticked by Tick suggested");
        Program other; other.name = L"Contoso Antivirus Pro";
        facts.antivirus.push_back({L"contoso antivirus pro", L"turned off"});
        v = judge(other, signalsFor(other, facts, {}));
        check(v.level == Level::Unwanted && v.tickable && v.reason.find(L"turned off") != std::wstring::npos,
              "an antivirus Windows Security reports off is often unwanted");

        Program french; french.name = L"Microsoft 365 - fr-fr";
        Program english; english.name = L"Microsoft 365 - en-us";
        v = judge(french, signalsFor(french, facts, {french, english}));
        check(v.level == Level::Look && !v.tickable, "an extra Office language is only worth a look");
        check(judge(english, signalsFor(english, facts, {french, english})).level == Level::None, "the display language stays");
        check(judge(french, signalsFor(french, facts, {french})).level == Level::None, "the only Office language is never extra");

        Program broken; broken.name = L"Gone Tool"; broken.uninstallerMissing = true;
        v = judge(broken, signalsFor(broken, facts, {}));
        check(v.level == Level::Unwanted && !v.tickable, "a broken entry is flagged but left to Forced removal");
        broken.systemComponent = true;
        check(judge(broken, signalsFor(broken, facts, {})).level == Level::None, "hidden entries are never judged");
    }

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
    auto guessed = atlas;
    guessed.locationGuessed = true;
    const auto guessedMatches = matchLeftovers({guessed}, {guessed}, {{Kind::Folder, atlas.location}}, roots);
    check(guessedMatches.size() == 1 && !guessedMatches[0].checked &&
          guessedMatches[0].reason.find(L"found from the program's own files") != std::wstring::npos,
          "a folder found from the icon path is offered but not ticked");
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

