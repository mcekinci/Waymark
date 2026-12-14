#include "../src/home_updates.hpp"
#include "../src/home_update_check.hpp"
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <iterator>

void need(bool condition, const char* message) {
 if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

int main() {
 using namespace home_updates;
 const WinHttpApi http;
 need(static_cast<bool>(http),"resolve WinHTTP offline");
 wchar_t actual[MAX_PATH]{},system[MAX_PATH]{},wow64[MAX_PATH]{};
 need(GetModuleFileNameW(http.module,actual,_countof(actual))!=0,"WinHTTP module path");
 GetSystemDirectoryW(system,_countof(system));
 GetSystemWow64DirectoryW(wow64,_countof(wow64));
 const auto module=[](const wchar_t* dir){return std::wstring(dir)+L"\\winhttp.dll";};
 need(!_wcsicmp(actual,module(system).c_str())||(wow64[0]&&!_wcsicmp(actual,module(wow64).c_str())),
      "WinHTTP comes from Windows' architecture-specific system directory");
 need(compare("0.9.7","0.9.7")==0,"equal");
 need(compare("v0.10.0","0.9.7")==1,"v prefix and numeric ordering");
 need(compare("0.9.6","0.9.7")==-1,"older");
 need(compare("0.9.7.5","0.9.7")==1,"four parts");
 need(compare("garbage","0.9.7")==std::nullopt,"invalid tag");
 need(compare("0.9.7.","0.9.7")==std::nullopt,"empty component");

 const std::string fixture=R"({"unknown":{"array":[0,true,null,-1.5e+2]},"tag_name":"v0.9.7.5","html_url":")" WAYMARK_RELEASE_URL R"(tag/v0.9.7.5","body":"New \u2605\nFixes","draft":false,"prerelease":false})";
 auto release=parse(fixture,"0.9.7");
 need(release.state==State::Newer&&release.version=="0.9.7.5"&&release.notes=="New \xE2\x98\x85\nFixes","release fixture");
 auto draft=fixture;
 draft.replace(draft.find("false"),5,"true");
 need(parse(draft,"0.9.7").state==State::Current,"draft ignored");
 auto prerelease=fixture;
 prerelease.replace(prerelease.rfind("false"),5,"true");
 need(parse(prerelease,"0.9.7").state==State::Current,"prerelease ignored");
 need(parseReleaseList("["+draft+","+prerelease+","+fixture+"]","0.9.7").state==State::Newer,
      "release-list fallback selects the first published beta");
 need(parseReleaseList("["+draft+"]","0.9.7").state==State::NoReleases&&
      parseReleaseList("[]","0.9.7").state==State::NoReleases,"an empty published list is a successful result");
 auto dated=fixture;
 dated.insert(dated.size()-1,R"(,"published_at":"2026-12-05T18:25:46Z")");
 need(parse(dated,"0.9.7").published=="2026-12-05","published date is parsed");
 std::ifstream notesFile("tests/fixtures/waymark-0.9.7.7-release.md",std::ios::binary);
 const std::string notes((std::istreambuf_iterator<char>(notesFile)),{});
 const auto revised=highlights(notes);
 const auto oldTop=notes.find("**Public beta.**");
 need(oldTop!=notes.npos&&highlights(std::string_view(notes).substr(oldTop)).items==revised.items&&
      revised.items.front().find("Setup checks")==0&&revised.more==3,"published body and older top choose the seven What's new highlights");
 need(highlights("- First\n- Second").items[1]=="Second","leading bullets");
 need(highlights("| Table |\n|---|\n<h2>HTML</h2>\n\nFirst *paragraph* with [link](https://example.com).\nMore text.\n\nOther").items.front()==
      "First paragraph with link. More text.","table, HTML, links and multiline paragraph");
 need(highlights("Only a paragraph.").items.front()=="Only a paragraph.","paragraph fallback");
 auto offsite=fixture;
 offsite.replace(offsite.find("github.com"),10,"example.org");
 need(parse(offsite,"0.9.7").state==State::Error,"off-site URL rejected");
 need(!safeUrl(WAYMARK_RELEASE_URL "../../other"),"path normalization rejected");
 need(parse(R"({"tag_name":"v0.9.8"})","0.9.7").state==State::Error,"missing fields rejected");
 auto wrongType=fixture;
 wrongType.replace(wrongType.find("false"),5,"\"false\"");
 need(parse(wrongType,"0.9.7").state==State::Error,"wrong types rejected");
 need(parse(std::string(maxResponse+1,' '),"0.9.7").state==State::Error,"oversized response");

 need(responseState(404)==State::NoReleases,"HTTP 404 means no published releases");
 need(responseState(503)==State::Error,"failed HTTP response");
 need(dot(true,false,false,false,State::Newer)==Dot::Hidden,"PE hides the update control");
 need(dot(false,false,false,false,State::Newer)==Dot::Hidden,"never checked");
 need(dot(false,false,false,true,State::Newer)==Dot::Hidden,"automatic switch off");
 need(dot(false,false,true,true,State::Newer)==Dot::Green,"newer release");
 need(dot(false,false,true,true,State::Current)==Dot::Hidden,"same version");
 need(dot(false,false,true,true,State::NoReleases)==Dot::Hidden,"no releases");
 need(dot(false,false,true,true,State::Offline)==Dot::Hidden,"offline");
 need(dot(false,false,true,true,State::Error)==Dot::Hidden,"failed check");
 need(dot(false,true,true,true,State::Current)==Dot::Spinner,"checking");

 std::int64_t now=5*day;
 int fetches=0;
 const auto clock=[&]{return now;};
 const auto fetch=[&]{++fetches;return Result{State::Current};};
 need(!scheduled(false,false,false,true,0,clock,fetch)&&fetches==0,"automatic switch");
 need(!scheduled(true,true,true,true,0,clock,fetch)&&fetches==0,"PE blocks even manual");
 need(!scheduled(false,true,false,false,0,clock,fetch)&&fetches==0,"offline");
 need(!scheduled(false,true,false,true,now-day+1,clock,fetch)&&fetches==0,"24-hour throttle");
 need(scheduled(false,true,false,true,now-day,clock,fetch).has_value()&&fetches==1,"due");
 need(scheduled(true,false,false,true,now,clock,fetch).has_value()&&fetches==2,"manual bypass");

 wchar_t temp[MAX_PATH]{},fixturePath[MAX_PATH]{};
 const auto length=GetTempPathW(_countof(temp),temp);
 need(length&&length<_countof(temp)&&GetTempFileNameW(temp,L"WUP",0,fixturePath),"owned preferences fixture");
 Preferences saved;
 const bool defaults=readPreferences(fixturePath,saved)&&saved.automatic&&saved.checkedMs==0;
 const bool original=WritePrivateProfileStringW(L"DiskImage",L"Folders",L"fixture",fixturePath)!=FALSE;
 const bool written=savePreferences(fixturePath,{false,now,State::Newer,release.version,release.url,release.notes});
 dismissVersion(fixturePath,release.version);
 need(dismissedVersion(fixturePath)==release.version,"Later remembers the release version");
 const bool readBack=readPreferences(fixturePath,saved)&&!saved.automatic&&saved.checkedMs==now&&saved.result==State::Newer&&
      saved.version==release.version&&saved.url==release.url&&saved.notes==release.notes;
 wchar_t unchanged[32]{};
 GetPrivateProfileStringW(L"DiskImage",L"Folders",L"",unchanged,_countof(unchanged),fixturePath);
 need(WritePrivateProfileStringW(L"HomeUpdates",L"State",L"1 123 2",fixturePath)!=FALSE&&
      readPreferences(fixturePath,saved)&&saved.legacyResult,"legacy Current may have been an HTTP 404");
 need(savePreferences(fixturePath,{true,now,State::Current})&&readPreferences(fixturePath,saved)&&
      saved.result==State::Current&&!saved.legacyResult,"verified Current survives restart");
 need(savePreferences(fixturePath,{true,now,State::NoReleases})&&readPreferences(fixturePath,saved)&&
      saved.result==State::NoReleases,"no releases survives restart");
 // Leave the check before it can publish a result, then reopen the same preferences.
 need(savePreferences(fixturePath,{true,now-day,State::Current}),"seed the last completed result");
 try {
  checkWithReservation(fixturePath,false,clock,[]() -> Result {throw 1;});
  need(false,"fixture must abandon the request");
 } catch(int) {}
 Preferences reopened;
 need(readPreferences(fixturePath,reopened)&&reopened.checkedMs==now-day&&
      reopened.result==State::Current,"reopening preserves the last completed result");
 const int beforeRetry=fetches;
 need(!checkWithReservation(fixturePath,false,clock,fetch)&&fetches==beforeRetry,
      "reopening before expiry does not duplicate the request");
 now+=reservationLifetime;
 need(checkWithReservation(fixturePath,false,clock,fetch).has_value()&&fetches==beforeRetry+1&&
      readPreferences(fixturePath,reopened)&&reopened.checkedMs==now&&reservation(fixturePath)==0,
      "reopening after expiry retries and commits only the completed result");
 ++now;
 need(checkWithReservation(fixturePath,true,clock,[]{return Result{State::Offline};}).has_value()&&
      readPreferences(fixturePath,reopened)&&reopened.result==State::Offline&&reopened.successfulMs==now-1&&
      automaticDelay(reopened,now)==retryInterval,"offline attempt preserves the last success and uses the short backoff");
 need(!checkWithReservation(fixturePath,false,clock,fetch),"offline retry waits for the backoff");
 now+=retryInterval;
 need(checkWithReservation(fixturePath,false,clock,fetch).has_value()&&readPreferences(fixturePath,reopened)&&
      reopened.successfulMs==now&&automaticDelay(reopened,now)==0,"a completed check never delays the next start");
 need(WritePrivateProfileStringW(L"HomeUpdates",L"State",L"1 123 1",fixturePath)&&readPreferences(fixturePath,reopened)&&
      reopened.successfulMs==0&&automaticDelay(reopened,now)==0,"legacy offline checks never receive the daily throttle");
 const bool removed=DeleteFileW(fixturePath)!=FALSE;
 need(defaults&&original&&written&&readBack&&std::wstring_view(unchanged)==L"fixture"&&removed,
      "update preferences round trip in the shared INI without changing other sections");
}
