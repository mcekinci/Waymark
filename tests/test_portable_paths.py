"""Keep raw temporary and roaming paths out of production Waymark storage."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
RAW_PATH = re.compile(
    r'\b(?:GetTempPath2?[AW]?|GetTempFileName[AW]?|temp_directory_path|'
    r'FOLDERID_RoamingAppData|CSIDL_APPDATA)\b|%(?:TEMP|TMP|APPDATA)%|'
    r'\b(?:GetEnvironmentVariable[AW]?|_wgetenv|getenv|environment|TC_SYS_ENV)\s*\(\s*'
    r'L?"(?:TEMP|TMP|APPDATA)"', re.I)

# Existing fixtures embedded in the tool, a local-root filename generator,
# and inspection/repair of other applications' data have specific allowances.
ALLOW = {
    'src/compact_bootstrap.cpp': ('GetTempFileNameW(local.c_str()',),
    'src/network_rescue.cpp': (
        'L"Waymark-import-test-"', 'L"Waymark-netundo-"', 'L"wm-nr-bundled"',
        'Staging work(fs::temp_directory_path())', 'Staging scratch(fs::temp_directory_path())', 'L"Waymark-Catalog-Preferences-"'),
    'src/temp_cleaner.cpp': ('L"WM-TC-UI-"',),
    'src/temp_cleaner_core.hpp': ('TC_SYS_ENV(L"TEMP")',),
    'src/windows_fixes.cpp': ('static std::wstring backupDir()', 'static std::wstring victimDir()'),
    'src/windows_fixes_core.hpp': ('Microsoft\\\\Windows\\\\Start Menu', 'pick(FIX_SYS_ANCHOR(roamingDir))'),
    'src/wayremove_live.hpp': (
        '&FOLDERID_Profile, &FOLDERID_LocalAppData, &FOLDERID_LocalAppDataLow, &FOLDERID_RoamingAppData',
        'for (const auto* id : {&FOLDERID_LocalAppData, &FOLDERID_LocalAppDataLow, &FOLDERID_RoamingAppData})'),
    'WaymarkFiles/src/app.cpp': ('L"Waymark-queue-%lu"',),
    'WaymarkFiles/src/private/system_overview.cpp': ('L"Waymark-production-report-selftest.txt"',),
    'WaymarkFiles/src/selftest.cpp': ('n=GetTempPathW(PATH_LIMIT,temporary)',),
}


class PortablePathsTest(unittest.TestCase):
    def test_production_source_uses_local_storage(self):
        hits = []
        for folder in ('src', 'WaymarkFiles/src', 'Apps'):
            for source in (ROOT / folder).rglob('*'):
                if (source.suffix not in {'.c', '.cpp', '.h', '.hpp'} or
                        source.stem.endswith(('_test', '_tests'))):
                    continue
                path = source.relative_to(ROOT).as_posix()
                for number, line in enumerate(source.read_text(encoding='utf-8-sig', errors='replace').splitlines(), 1):
                    if line.lstrip().startswith('//') or not RAW_PATH.search(line):
                        continue
                    if not any(fragment in line for fragment in ALLOW.get(path, ())):
                        hits.append(f'{path}:{number}: {line.strip()}')
        self.assertFalse(hits, '\n'.join(hits))


if __name__ == '__main__':
    unittest.main()
