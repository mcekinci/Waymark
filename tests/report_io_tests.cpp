#include "../src/log_tail.hpp"
#include "../src/recovery_report.hpp"
#include <filesystem>
#include <cstdio>
int main(){namespace fs=std::filesystem;wchar_t tmp[32768]{};GetTempPathW(32768,tmp);auto root=fs::path(tmp)/(L"Waymark-report-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));fs::create_directory(root);bool ok=true;
 auto check=[&](std::vector<BYTE> bytes,const std::wstring& expected){auto file=root/L"output.bin";HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);DWORD wrote=0;ok=ok&&h!=INVALID_HANDLE_VALUE&&WriteFile(h,bytes.data(),(DWORD)bytes.size(),&wrote,nullptr)&&wrote==bytes.size();if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);ok=ok&&report_io::Tail(file.wstring())==expected;};
 check({255,254,'A',0,'B',0},L"AB");check({'A',0,'B',0,'C',0,'D',0,'E',0,'F',0},L"ABCDEF");
 check({239,187,191,'A',0xc3,0xa9},L"A\u00e9");check({'H','e','l','l','o'},L"Hello");
 std::vector<BYTE> chinese={255,254};for(int n=0;n<40000;++n){chinese.push_back(0x2d);chinese.push_back(0x4e);}check(chinese,std::wstring(32768,L'\u4e2d'));
 std::vector<BYTE> utf8(70000,'x');utf8.push_back(0xe2);utf8.push_back(0x82);utf8.push_back(0xac);check(utf8,std::wstring(65533,L'x')+L"\u20ac");
 report_io::Outcome result;report_io::Finish(result,0,L"fixture-output",[](const std::wstring&){return false;});ok=ok&&result.finished&&!result.persisted&&result.code==0&&!result.text.empty();
 std::wstring exported;result.persisted=[&](){exported=result.text;return true;}();ok=ok&&result.persisted&&exported.find(L"exit code 0")!=exported.npos;
 recovery_report::SessionSave summary;
 const auto saved=(root/L"session.txt").wstring(), command=(root/L"command.txt").wstring();
 ok=ok&&recovery_report::save(command,L"Command evidence");
 summary.update(saved,L"Earlier session");
 ok=ok&&!summary.pending&&summary.openPath(command)==saved&&report_io::Tail(saved)==L"Earlier session";
 HANDLE lock=CreateFileW(saved.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
 ok=ok&&lock!=INVALID_HANDLE_VALUE;
 summary.update(saved,L"Latest session");
 ok=ok&&summary.pending&&summary.openPath(command)==command&&summary.latest==L"Latest session"&&report_io::Tail(saved)==L"Earlier session";
 fs::remove(command);
 ok=ok&&summary.openPath(command)==saved;
 if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);
 const auto exportedPath=(root/L"exported.txt").wstring();
 ok=ok&&recovery_report::save(exportedPath,summary.latest)&&report_io::Tail(exportedPath)==L"Latest session";
 summary.update(saved,summary.latest);
 ok=ok&&!summary.pending&&summary.openPath(command)==saved&&report_io::Tail(saved)==L"Latest session";
 fs::remove(saved);fs::remove(exportedPath);
 const auto privateRoot=(root/L"Waymark").wstring();
 fs::create_directory(privateRoot);
 fs::create_directory(root/L"Waymark-shared");
 const auto local=(root/L"Waymark"/L"local.txt").wstring();
 const auto external=(root/L"Waymark-shared"/L"export.txt").wstring();
 const auto escaped=(root/L"Waymark"/L".."/L"outside.txt").wstring();
 const std::wstring privateText=LR"(Path: "C:)" LR"(\Users\Ada Test\a.exe"; D:)" LR"(/uSeRs/Other/b.exe; C:)" LR"(\Users\Third)";
 const std::wstring shareText=LR"(Path: "%USERPROFILE%\a.exe"; %USERPROFILE%/b.exe; %USERPROFILE%)";
 ok=ok&&report_privacy::forDestination(local,privateText,privateRoot)==privateText;
 ok=ok&&report_privacy::forDestination(external,privateText,privateRoot)==shareText;
 ok=ok&&report_privacy::forDestination(escaped,privateText,privateRoot)==shareText;
 ok=ok&&report_privacy::forDestination(local,privateText,L"")==shareText;
 ok=ok&&report_privacy::redact(LR"(C:)" LR"(\Users\; C:\UsersBackup\Fixture; \\?\C:)" LR"(\Users\Test\x)")==
        LR"(C:)" LR"(\Users\; C:\UsersBackup\Fixture; %USERPROFILE%\x)";
 ok=ok&&recovery_report::save(external,privateText)&&report_io::Tail(external)==shareText;
 const std::vector<std::wstring> known={LR"(D:\Profiles\Ada)",LR"(D:\Profiles\Ada\Nested)"};
 ok=ok&&report_privacy::redact(LR"("D:/profiles/ada/file"; D:\Profiles\Ada2\x; \\?\D:\Profiles\Ada\Nested\a)",known)==
        LR"("%USERPROFILE%/file"; D:\Profiles\Ada2\x; %USERPROFILE%\a)";
 ok=ok&&report_privacy::redact(LR"(C:)" LR"(\Users\Smith, Alice\a; C:)" LR"(\Users\A;B (QA)\b; "C:)" LR"(\Users\Smith, Alice")")==
        LR"(%USERPROFILE%\a; %USERPROFILE%\b; "%USERPROFILE%")";
 ok=ok&&report_privacy::forDestination(external,LR"(D:\Profiles\Ada\one, two)",privateRoot,known)==LR"(%USERPROFILE%\one, two)";
 const auto privateLog=recovery_report::detailPrefix(external,privateRoot);
 ok=ok&&privateLog==(root/L"Waymark"/L"Logs"/L"Recovery"/L"export.txt").wstring();
 ok=ok&&recovery_report::prepareDetails(privateLog,privateRoot)&&report_privacy::isLocal(privateLog,privateRoot);
 fs::remove(root/L"Waymark"/L"Logs"/L"Recovery");fs::remove(root/L"Waymark"/L"Logs");
 fs::remove(external);fs::remove(root/L"Waymark");fs::remove(root/L"Waymark-shared");
 fs::remove(root/L"output.bin");fs::remove(root);puts(ok?"PASS: UTF-8/UTF-16 short and long tails; failed report persistence retains exportable outcome":"FAIL: report I/O");return ok?0:1;}
