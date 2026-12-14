#pragma once
#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace wayremove {
enum class Source { HKLM64, HKLM32, HKCU };
enum class Kind { Folder, RegistryKey, Service, Task, Startup, Shortcut, Association };

struct Program {
    std::wstring name, publisher, version, installDate, location, icon, uninstall, quietUninstall;
    std::wstring key, productCode, parentKey, releaseType;
    std::uint32_t sizeKB = 0;
    bool systemComponent = false, minorUpgrade = false, windowsInstaller = false;
    bool store = false; // a Store app of this account: removed with Remove-AppxPackage, no leftover scan
    Source source = Source::HKCU;
};

struct Command {
    std::wstring executable, arguments;
    bool msi = false;
    bool perUser = false;
    bool store = false;
};

struct Candidate {
    Kind kind;
    std::wstring path, target, value;
    Source source = Source::HKCU;
    bool protectedItem = false;
    std::wstring evidence;

    Candidate(Kind type, std::wstring name, std::wstring executable = {}, std::wstring entry = {},
              Source origin = Source::HKCU, bool protect = false, std::wstring snapshot = {})
        : kind(type), path(std::move(name)), target(std::move(executable)), value(std::move(entry)),
          source(origin), protectedItem(protect), evidence(std::move(snapshot)) {}
};

struct Match {
    Candidate item;
    std::wstring reason;
    bool checked = false;
};

inline std::wstring trim(const std::wstring& input) {
    const auto first = input.find_first_not_of(L" \t\r\n");
    return first == std::wstring::npos ? L"" : input.substr(first, input.find_last_not_of(L" \t\r\n") - first + 1);
}

inline std::wstring lower(std::wstring input) {
    for (auto& ch : input) ch = static_cast<wchar_t>(std::towlower(ch));
    return input;
}

inline bool productGuid(const std::wstring& code) {
    if (code.size() != 38 || code.front() != L'{' || code.back() != L'}') return false;
    for (std::size_t i = 1; i < 37; ++i) {
        if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (code[i] != L'-') return false;
        } else if (std::wstring_view(L"0123456789abcdefABCDEF").find(code[i]) == std::wstring_view::npos) return false;
    }
    return true;
}

inline std::wstring filePath(std::wstring path) {
    path = trim(path);
    if (path.size() > 1 && path.front() == L'"' && path.back() == L'"') path = path.substr(1, path.size() - 2);
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.size() < 3 || lower(path.substr(0, 1)).find_first_not_of(L"abcdefghijklmnopqrstuvwxyz") != std::wstring::npos ||
        path[1] != L':' || path[2] != L'\\') return {};
    while (path.size() > 3 && path.back() == L'\\') path.pop_back();
    for (std::size_t start = 3; start < path.size();) {
        const auto end = path.find(L'\\', start);
        const auto part = path.substr(start, end == std::wstring::npos ? end : end - start);
        if (part.empty() || part.back() == L'.' || part.back() == L' ' ||
            part.find_first_of(L":*?\"<>|") != std::wstring::npos ||
            std::any_of(part.begin(), part.end(), [](wchar_t ch) { return ch < 32; })) return {};
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return path;
}

inline bool within(const std::wstring& path, const std::wstring& root) {
    return !root.empty() && (path == root ||
           (path.size() > root.size() && path.compare(0, root.size(), root) == 0 &&
            (root.back() == L'\\' || path[root.size()] == L'\\')));
}

inline std::wstring leaf(const std::wstring& path) {
    const auto pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

inline bool hidden(const Program& program) {
    const auto type = lower(trim(program.releaseType));
    return program.systemComponent || program.minorUpgrade || !trim(program.parentKey).empty() ||
           type.find(L"update") != std::wstring::npos || type.find(L"hotfix") != std::wstring::npos ||
           type.find(L"service pack") != std::wstring::npos;
}

// One line of the Store app list: full name|framework|non-removable|signature kind|version|install folder|publisher.
struct StoreLine {
    std::wstring full, signature, version, location, publisher;
    bool framework = false, nonRemovable = false;
};
inline bool parseStoreLine(const std::wstring& line, StoreLine& out) {
    std::vector<std::wstring> parts;
    std::size_t start = 0;
    for (int i = 0; i < 6; ++i) {
        const auto bar = line.find(L'|', start);
        if (bar == std::wstring::npos) return false;
        parts.push_back(line.substr(start, bar - start));
        start = bar + 1;
    }
    parts.push_back(line.substr(start));
    StoreLine s;
    s.full = trim(parts[0]);
    s.framework = parts[1] == L"1";
    s.nonRemovable = parts[2] == L"1";
    s.signature = trim(parts[3]);
    s.version = trim(parts[4]);
    s.location = trim(parts[5]);
    s.publisher = trim(parts[6]);
    if (s.full.empty()) return false;
    out = std::move(s);
    return true;
}
// Package full names are letters, digits and . _ - ~ only; anything else never reaches a command line.
inline bool safePackageName(const std::wstring& full) {
    return !full.empty() && full.size() < 256 &&
           std::all_of(full.begin(), full.end(), [](wchar_t c) {
               return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
                      c == L'.' || c == L'_' || c == L'-' || c == L'~';
           });
}
// "CN=Contoso Ltd, O=Contoso Ltd, C=US" -> "Contoso Ltd".
inline std::wstring certificateName(const std::wstring& subject) {
    const auto at = lower(subject).find(L"cn=");
    if (at == std::wstring::npos) return trim(subject);
    const auto value = subject.substr(at + 3);
    const auto comma = value.find(L',');
    return trim(comma == std::wstring::npos ? value : value.substr(0, comma));
}
// Not offered: packages Windows marks non-removable or names unsafely. Frameworks and system-signed packages show only with Show system entries.
inline bool storeProgram(const StoreLine& line, const std::wstring& displayName, const std::wstring& publisherName,
                         const std::wstring& powershell, Program& out) {
    if (line.nonRemovable || !safePackageName(line.full)) return false;
    Program p;
    const auto underscore = line.full.find(L'_');
    p.name = trim(displayName).empty() ? line.full.substr(0, underscore) : trim(displayName);
    p.publisher = trim(publisherName).empty() ? certificateName(line.publisher) : trim(publisherName);
    p.version = line.version;
    p.location = line.location;
    p.key = L"Store\\" + line.full;
    p.store = true;
    p.source = Source::HKCU;
    p.systemComponent = line.framework || lower(line.signature) == L"system";
    if (!powershell.empty())
        p.quietUninstall = L"\"" + powershell + L"\" -NoProfile -NonInteractive -Command \"Remove-AppxPackage -Package '" + line.full + L"'\"";
    out = std::move(p);
    return true;
}

// Windows removes a Store app's own folders with it; matching its name elsewhere would reach unrelated programs.
inline std::vector<Program> leftoverTargets(const std::vector<Program>& chosen) {
    std::vector<Program> targets;
    for (const auto& program : chosen)
        if (!program.store) targets.push_back(program);
    return targets;
}

inline bool sameProduct(const Program& a, const Program& b) {
    if (a.source != b.source) {
        if (a.source == Source::HKCU || b.source == Source::HKCU) return false;
        if (productGuid(a.productCode) && lower(a.productCode) == lower(b.productCode)) return true;
    }
    return !a.key.empty() && lower(a.key) == lower(b.key) &&
           lower(a.name) == lower(b.name) && lower(a.publisher) == lower(b.publisher) &&
           lower(a.version) == lower(b.version) && lower(filePath(a.location)) == lower(filePath(b.location)) &&
           lower(trim(a.uninstall)) == lower(trim(b.uninstall));
}

inline std::vector<Program> visiblePrograms(std::vector<Program> inventory, bool showSystem) {
    std::stable_sort(inventory.begin(), inventory.end(), [](const Program& a, const Program& b) { return a.source < b.source; });
    std::vector<Program> result;
    for (auto& program : inventory) {
        if (trim(program.name).empty() || (!showSystem && hidden(program))) continue;
        if (std::none_of(result.begin(), result.end(), [&](const Program& existing) { return sameProduct(existing, program); }))
            result.push_back(std::move(program));
    }
    return result;
}

inline Command parseCommand(const std::wstring& raw, const std::wstring& fallbackCode = {}) {
    const auto line = trim(raw);
    if (line.empty()) return productGuid(fallbackCode) ? Command{L"msiexec.exe", L"/X " + fallbackCode, true} : Command{};
    Command result;
    std::size_t end;
    if (line.front() == L'"') {
        end = line.find(L'"', 1);
        if (end == std::wstring::npos || end == 1 || (end + 1 < line.size() && !std::iswspace(line[end + 1]))) return {};
        result.executable = line.substr(1, end - 1);
        ++end;
    } else {
        const auto folded = lower(line);
        end = folded.find_first_of(L" \t");
        if (folded.substr(0, end) != L"msiexec" && folded.substr(0, end) != L"msiexec.exe") {
            for (auto pos = folded.find(L".exe"); pos != std::wstring::npos; pos = folded.find(L".exe", pos + 4)) {
                if (pos + 4 == line.size() || line[pos + 4] == L' ' || line[pos + 4] == L'\t') {
                    end = pos + 4;
                    break;
                }
            }
        }
        result.executable = line.substr(0, end);
    }
    result.arguments = end == std::wstring::npos ? L"" : trim(line.substr(end));
    const auto name = lower(leaf(result.executable));
    if (name != L"msiexec" && name != L"msiexec.exe") {
        if (name.size() < 5 || name.substr(name.size() - 4) != L".exe") return {};
        return result;
    }

    const auto args = lower(result.arguments);
    std::wstring code = fallbackCode, remainder;
    if (!args.empty()) {
        std::size_t verb = 0;
        if (args.find(L"/uninstall ") == 0) verb = 10;
        else if (args.find(L"/package ") == 0) verb = 8;
        else if (args.find(L"/i") == 0 || args.find(L"/x") == 0) verb = 2;
        else return {};
        auto operand = trim(result.arguments.substr(verb));
        const bool quoted = !operand.empty() && operand.front() == L'"';
        if (quoted) operand.erase(0, 1);
        if (operand.size() < 38 || (quoted && (operand.size() < 39 || operand[38] != L'"'))) return {};
        code = operand.substr(0, 38);
        const std::size_t after = quoted ? 39 : 38;
        if (operand.size() > after && !std::iswspace(operand[after])) return {};
        remainder = trim(operand.substr(after));
        // Only MSI display and restart options can follow the product code.
        for (std::size_t start = 0; start < remainder.size();) {
            const auto stop = remainder.find_first_of(L" \t", start);
            const auto option = lower(remainder.substr(start, stop == std::wstring::npos ? stop : stop - start));
            if (option != L"/quiet" && option != L"/passive" && option != L"/norestart" &&
                option != L"/q" &&
                option != L"/qn" && option != L"/qb" && option != L"/qr" && option != L"/qf" &&
                option != L"/qb!" && option != L"/qb-!" && option != L"/qn+") return {};
            if (stop == std::wstring::npos) break;
            start = remainder.find_first_not_of(L" \t", stop);
        }
    }
    if (!productGuid(code) || (productGuid(fallbackCode) && lower(fallbackCode) != lower(code))) return {};
    return {L"msiexec.exe", L"/X " + code + (remainder.empty() ? L"" : L" " + remainder), true};
}

inline bool selectedProduct(const Program& program, const std::vector<Program>& targets) {
    return std::any_of(targets.begin(), targets.end(), [&](const Program& row) { return sameProduct(program, row); });
}

inline bool namePart(const std::wstring& name) {
    return !name.empty() && name != L"." && name != L".." &&
        name.find_first_of(L"\\/:*?\"<>|%") == std::wstring::npos &&
        std::none_of(name.begin(), name.end(), [](wchar_t ch) { return ch < 32; });
}

inline std::wstring withoutProductSuffix(const std::wstring& name, const std::wstring& version) {
    const auto folded = lower(name);
    for (std::wstring_view suffix : {L" (x64)", L" (x86)", L" (32-bit)", L" (64-bit)", L" x64", L" x86",
                                   L" x64/x86", L" x86/x64", L" (x64/x86)", L" (x86/x64)"}) {
        if (name.size() > suffix.size() && folded.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
            return trim(name.substr(0, name.size() - suffix.size()));
    }
    const auto split = name.find_last_of(L" \t");
    if (split == std::wstring::npos) return {};
    auto token = folded.substr(split + 1);
    if (token.size() > 2 && token.front() == L'(' && token.back() == L')')
        token = token.substr(1, token.size() - 2);
    const bool prefixed = token.size() > 1 && token.front() == L'v';
    if (prefixed) token.erase(0, 1);
    auto prefix = trim(name.substr(0, split));
    const auto marker = lower(prefix).rfind(L" version");
    const bool labeled = marker != std::wstring::npos && marker + 8 == prefix.size();
    const bool digits = !token.empty() && token.front() != L'.' && token.back() != L'.' &&
        token.find(L"..") == std::wstring::npos && token.find_first_not_of(L"0123456789.") == std::wstring::npos;
    if (digits && (prefixed || labeled || token == version || token.find(L'.') != std::wstring::npos))
        return labeled ? trim(prefix.substr(0, marker)) : prefix;
    return {};
}

inline std::vector<std::wstring> productNameVariants(const Program& program) {
    std::vector<std::wstring> names;
    std::set<std::wstring> added;
    const auto display = trim(program.name);
    const auto publisher = lower(trim(program.publisher));
    const auto version = lower(trim(program.version));
    const auto add = [&](std::wstring name) {
        for (; !name.empty(); name = withoutProductSuffix(name, version)) {
            const auto folded = lower(name);
            if (namePart(name) && folded != publisher && added.insert(folded).second) names.push_back(name);
        }
    };
    add(display);
    const auto folded = lower(display);
    auto company = publisher;
    for (std::wstring_view suffix : {L" inc.", L" inc", L" ltd.", L" ltd", L" llc", L" corp.", L" corp",
                                   L" corporation", L" limited", L" company", L" co.", L" co"}) {
        if (company.size() > suffix.size() &&
            company.compare(company.size() - suffix.size(), suffix.size(), suffix) == 0) {
            company.resize(company.size() - suffix.size());
            if (company.back() == L',') company.pop_back();
            break;
        }
    }
    for (const auto& prefix : {publisher, company, publisher.substr(0, publisher.find_first_of(L" \t"))}) {
        if (!prefix.empty() && folded.size() > prefix.size() && folded.compare(0, prefix.size(), prefix) == 0 &&
            (folded[prefix.size()] == L' ' || folded[prefix.size()] == L'\t')) {
            add(trim(display.substr(prefix.size())));
            break;
        }
    }
    add(leaf(filePath(program.location)));
    return names;
}

inline bool genericProductName(const std::wstring& name) {
    constexpr std::wstring_view generic[] = {L"app", L"apps", L"application", L"applications", L"cache", L"classes",
        L"clients", L"common", L"common files", L"config", L"data", L"default", L"desktop", L"drivers",
        L"installer", L"local", L"locallow", L"logs", L"microsoft", L"plugins", L"policies", L"program",
        L"programs", L"registeredapplications", L"resources", L"roaming", L"runtime", L"settings", L"shared",
        L"system", L"temp", L"test", L"tools", L"uninstall", L"update", L"updates", L"updater", L"windows",
        L"windows nt", L"wow6432node"};
    return std::find(std::begin(generic), std::end(generic), name) != std::end(generic);
}

struct ProductPaths {
    std::vector<std::wstring> nested, bare;
};

inline ProductPaths productPaths(const Program& program) {
    ProductPaths paths;
    const auto publisher = trim(program.publisher);
    for (const auto& name : productNameVariants(program)) {
        if (namePart(publisher)) paths.nested.push_back(publisher + L"\\" + name);
        if (name.size() >= 4 && !genericProductName(lower(name))) paths.bare.push_back(name);
    }
    return paths;
}

inline bool protectedSoftwarePath(const std::wstring& relative) {
    const auto split = relative.find(L'\\');
    const auto top = relative.substr(0, split);
    if (top == L"classes" || top == L"clients" || top == L"policies" || top == L"registeredapplications" ||
        top == L"wow6432node") return true;
    return top == L"microsoft" && (split == std::wstring::npos || genericProductName(relative.substr(split + 1)) ||
        relative == L"microsoft\\cryptography" || relative == L"microsoft\\systemcertificates");
}

inline bool protectedPath(const std::wstring& path, const std::vector<std::wstring>& roots) {
    if (path.size() <= 3) return true;
    for (const auto& entry : roots) {
        const auto root = lower(filePath(entry));
        if (root.empty()) continue;
        const auto segment = leaf(root);
        if (within(root, path)) return true;
        if (!within(path, root)) continue;
        if (segment == L"windows" || segment == L"winnt" || segment == L"system32" ||
            segment == L"syswow64" || segment == L"common files" || segment == L"wayremove") return true;
        if ((segment == L"users" || segment == L"documents and settings") &&
            path.find(L'\\', root.size() + 1) == std::wstring::npos) return true;
    }
    return path.find(L"\\common files\\") != std::wstring::npos ||
           path.find(L"\\system32\\") != std::wstring::npos ||
           leaf(path) == L"common files" || leaf(path) == L"system32" ||
           leaf(path) == L"windows" || leaf(path) == L"syswow64" ||
           leaf(path) == L"program files" || leaf(path) == L"program files (x86)" ||
           leaf(path) == L"appdata" || leaf(path) == L"programdata" || leaf(path) == L"users";
}

inline std::vector<Match> matchLeftovers(const std::vector<Program>& targets, const std::vector<Program>& inventory,
                                        const std::vector<Candidate>& candidates, const std::vector<std::wstring>& roots,
                                        const std::vector<std::wstring>& dataRoots = {}) {
    std::vector<std::wstring> occupied;
    std::set<std::wstring> claimedNested, claimedBare, publishers;
    for (const auto& program : inventory) {
        if (selectedProduct(program, targets)) continue;
        const auto path = lower(filePath(program.location));
        if (!path.empty()) occupied.push_back(path);
        const auto paths = productPaths(program);
        for (const auto& name : paths.nested) claimedNested.insert(lower(name));
        for (const auto& name : paths.bare) claimedBare.insert(lower(name));
        publishers.insert(lower(trim(program.publisher)));
    }
    for (const auto& target : targets) publishers.insert(lower(trim(target.publisher)));
    auto foldedRoots = roots;
    for (auto& root : foldedRoots) root = lower(filePath(root));
    std::vector<std::wstring> foldedDataRoots;
    for (const auto& root : dataRoots) foldedDataRoots.push_back(lower(filePath(root)));
    std::vector<ProductPaths> targetPaths;
    for (const auto& target : targets) {
        auto paths = productPaths(target);
        for (auto& name : paths.nested) name = lower(name);
        for (auto& name : paths.bare) name = lower(name);
        targetPaths.push_back(std::move(paths));
    }
    const auto inferred = [&](const std::wstring& relative, const ProductPaths& paths, bool allowBare) {
        if (relative.find(L'\\') == std::wstring::npos) {
            return allowBare && publishers.count(relative) == 0 && claimedBare.count(relative) == 0 &&
                std::find(paths.bare.begin(), paths.bare.end(), relative) != paths.bare.end();
        }
        return claimedNested.count(relative) == 0 &&
            std::find(paths.nested.begin(), paths.nested.end(), relative) != paths.nested.end();
    };
    const auto shared = [&](const std::wstring& path, bool directory) {
        return std::any_of(occupied.begin(), occupied.end(), [&](const std::wstring& other) {
            return within(path, other) || (directory && within(other, path));
        });
    };
    std::set<std::tuple<Kind, Source, std::wstring, std::wstring>> added;
    std::vector<Match> matches;
    for (const auto& item : candidates) {
        if (item.protectedItem || item.path.empty()) continue;
        const auto path = lower(item.kind == Kind::Folder ? filePath(item.path) : item.path);
        if (path.empty() || (item.kind == Kind::Folder && (protectedPath(path, roots) || shared(path, true)))) continue;
        const auto exe = lower(filePath(item.target));
        Match best{item, {}, false};
        for (size_t index = 0; index < targets.size(); ++index) {
            const auto& program = targets[index];
            if (program.source == Source::HKCU && item.source != Source::HKCU) continue;
            const auto location = lower(filePath(program.location));
            std::wstring reason;
            bool tick = false;
            if (item.kind == Kind::Folder) {
                if (publishers.count(leaf(path)) != 0) continue;
                if (path == location) {
                    reason = L"Registered install folder for " + program.name;
                    tick = true;
                } else {
                    for (const auto& root : foldedRoots) {
                        if (path == root || !within(path, root)) continue;
                        const auto relative = path.substr(root.size() + (root.back() == L'\\' ? 0 : 1));
                        const bool allowBare = std::find(foldedDataRoots.begin(), foldedDataRoots.end(), root) != foldedDataRoots.end();
                        if (inferred(relative, targetPaths[index], allowBare)) {
                            reason = L"Exact product folder name for " + program.name;
                            break;
                        }
                    }
                }
            } else if (item.kind == Kind::RegistryKey) {
                if (std::any_of(inventory.begin(), inventory.end(), [&](const Program& entry) {
                    return entry.source == item.source && lower(entry.key) == path && sameProduct(entry, program);
                })) {
                    reason = L"Uninstall registration for " + program.name;
                    tick = true;
                } else if (path.compare(0, 9, L"software\\") == 0 && !protectedSoftwarePath(path.substr(9)) &&
                           inferred(path.substr(9), targetPaths[index], true))
                    reason = L"Exact product registry key name for " + program.name;
            } else if (!exe.empty() && !location.empty() && !protectedPath(location, roots) &&
                       exe != location && within(exe, location) && !shared(exe, false)) {
                reason = L"Points inside the registered install folder for " + program.name;
                // Startup entries and shortcuts into the program's own folder are dead once it is gone; services,
                // tasks and file associations stay for the technician to tick.
                tick = item.kind == Kind::Startup || item.kind == Kind::Shortcut;
            }
            if (reason.empty()) continue;
            if (best.reason.empty() || tick) {
                best.reason = std::move(reason);
                best.checked = tick;
            }
            if (tick) break;
        }
        if (!best.reason.empty() && added.emplace(item.kind, item.source, path, lower(item.value)).second)
            matches.push_back(std::move(best));
    }
    return matches;
}

inline std::wstring displaySize(std::uint64_t kilobytes) {
    if (!kilobytes) return {};
    if (kilobytes < 1024) return std::to_wstring(kilobytes) + L" KB";
    const wchar_t* units[] = {L" MB", L" GB", L" TB", L" PB", L" EB", L" ZB"};
    std::uint64_t unit = 1024;
    std::size_t index = 0;
    for (;;) {
        const auto whole = kilobytes / unit;
        const auto tenth = (kilobytes % unit * 10 + unit / 2) / unit;
        if (index == 5 || (whole < 1024 && whole * 10 + tenth < 10240)) {
            return std::to_wstring(whole + tenth / 10) + L"." + std::to_wstring(tenth % 10) + units[index];
        }
        unit *= 1024;
        ++index;
    }
}

inline std::wstring report(const std::vector<std::wstring>& lines) {
    std::wstring result = L"Waymark WayRemove report\r\n\r\n";
    for (const auto& line : lines) result += line + L"\r\n";
    return result;
}
}

