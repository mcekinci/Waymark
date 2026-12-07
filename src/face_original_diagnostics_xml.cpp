#include "report_privacy.hpp"
#include "wdiag_results.hpp"
#include <msxml6.h>
#include <algorithm>
#include <map>
#include <set>
#include <cwctype>
#include <sstream>
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"oleaut32.lib")
namespace face {
namespace {
template<class T>struct Com {T* p=nullptr;Com()=default;~Com(){if(p)p->Release();}Com(const Com&)=delete;Com& operator=(const Com&)=delete;Com(Com&& value)noexcept:p(value.p){value.p=nullptr;}Com& operator=(Com&& value)noexcept{if(p)p->Release();p=value.p;value.p=nullptr;return *this;}};
struct Bstr {BSTR value;explicit Bstr(const wchar_t* text):value(SysAllocString(text)){}~Bstr(){SysFreeString(value);}};
struct Apartment {HRESULT status=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(status))CoUninitialize();}};
[[noreturn]]void fail(const wchar_t* message){throw std::wstring(message);}
void require(HRESULT result,const wchar_t* message){if(FAILED(result))fail(message);}
std::wstring safe(BSTR raw){std::wstring text=raw?std::wstring(raw,SysStringLen(raw)):L"";if(text.size()>4096)fail(L"A diagnostic field exceeded its text limit.");for(wchar_t c:text)if(c<32&&c!=L'\r'&&c!=L'\n'&&c!=L'\t')fail(L"Invalid control character in diagnostic output.");auto first=text.find_first_not_of(L" \t\r\n"),last=text.find_last_not_of(L" \t\r\n");return first==std::wstring::npos?L"":text.substr(first,last-first+1);}
std::wstring lower(std::wstring text){std::transform(text.begin(),text.end(),text.begin(),[](wchar_t c){return wchar_t(towlower(c));});return text;}
std::wstring name(IXMLDOMNode* node){BSTR value=nullptr;require(node->get_baseName(&value),L"Cannot read XML node name.");if(!value)require(node->get_nodeName(&value),L"Cannot read XML node name.");std::wstring text=safe(value);SysFreeString(value);auto colon=text.find(L':');return colon==std::wstring::npos?text:text.substr(colon+1);}
std::vector<Com<IXMLDOMNode>> children(IXMLDOMNode* node,const wchar_t* requested){
 Com<IXMLDOMNodeList> list;require(node->get_childNodes(&list.p),L"Cannot read XML children.");long count=0;list.p->get_length(&count);std::vector<Com<IXMLDOMNode>> result;
 for(long i=0;i<count;++i){Com<IXMLDOMNode> item;list.p->get_item(i,&item.p);DOMNodeType type=NODE_INVALID;if(item.p)item.p->get_nodeType(&type);if(type==NODE_ELEMENT&&name(item.p)==requested)result.push_back(std::move(item));}
 return result;
}
Com<IXMLDOMNode> child(IXMLDOMNode* node,const wchar_t* requested,bool required=true){auto found=children(node,requested);if(found.size()>1||(required&&found.empty()))fail(L"A required diagnostic XML field is missing or duplicated.");return found.empty()?Com<IXMLDOMNode>{}:std::move(found[0]);}
std::wstring text(IXMLDOMNode* node,const wchar_t* requested,bool required=true){auto item=child(node,requested,required);if(!item.p)return {};BSTR value=nullptr;require(item.p->get_text(&value),L"Cannot read diagnostic text.");std::wstring result=safe(value);SysFreeString(value);return result;}
std::wstring attr(IXMLDOMNode* node,const wchar_t* requested,bool required=true){Com<IXMLDOMNamedNodeMap> attributes;require(node->get_attributes(&attributes.p),L"Cannot read diagnostic attributes.");Com<IXMLDOMNode> item;Bstr key(requested);if(attributes.p)attributes.p->getNamedItem(key.value,&item.p);if(!item.p){if(required)fail(L"A diagnostic identity attribute is missing.");return {};}
 BSTR value=nullptr;require(item.p->get_text(&value),L"Cannot read diagnostic attribute.");std::wstring result=safe(value);SysFreeString(value);return result;}
unsigned number(const std::wstring& value){if(value.empty()||value.size()>10)fail(L"A diagnostic index is invalid.");unsigned long long parsed=0;for(wchar_t c:value){if(c<L'0'||c>L'9')fail(L"A diagnostic index is invalid.");parsed=parsed*10+unsigned(c-L'0');if(parsed>0xffffffffull)fail(L"A diagnostic index is out of range.");}return unsigned(parsed);}
void structure(IXMLDOMNode* node,unsigned depth,unsigned& count){if(depth>32||++count>10000)fail(L"Diagnostic XML exceeds its structure limit.");Com<IXMLDOMNodeList> list;node->get_childNodes(&list.p);long length=0;if(list.p)list.p->get_length(&length);for(long i=0;i<length;++i){Com<IXMLDOMNode> item;list.p->get_item(i,&item.p);if(item.p)structure(item.p,depth+1,count);}}
std::wstring decode(const std::vector<unsigned char>& bytes){if(bytes.empty()||bytes.size()>4*1024*1024)fail(L"No bounded diagnostic result document was returned.");std::wstring result;
 if(bytes.size()>=2&&((bytes[0]==0xff&&bytes[1]==0xfe)||(bytes[0]==0xfe&&bytes[1]==0xff))){if(bytes.size()%2)fail(L"Invalid UTF-16 diagnostic output.");for(size_t i=2;i<bytes.size();i+=2)result.push_back(wchar_t(bytes[0]==0xff?bytes[i]|unsigned(bytes[i+1])<<8:bytes[i+1]|unsigned(bytes[i])<<8));}
 else {int length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,reinterpret_cast<const char*>(bytes.data()),int(bytes.size()),nullptr,0);if(!length)fail(L"Invalid UTF-8 diagnostic output.");result.resize(length);MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,reinterpret_cast<const char*>(bytes.data()),int(bytes.size()),result.data(),length);if(!result.empty()&&result[0]==0xfeff)result.erase(0,1);}
 if(result.find(L'\0')!=std::wstring::npos)fail(L"Diagnostic XML contains an embedded null.");auto folded=lower(result);if(folded.find(L"<!doctype")!=std::wstring::npos||folded.find(L"<!entity")!=std::wstring::npos)fail(L"Diagnostic XML declarations and external entities are forbidden.");return result;
}
TestState state(const std::wstring& value){auto s=lower(value);if(s==L"passed")return TestState::Passed;if(s==L"failed")return TestState::Failed;if(s==L"warning")return TestState::Warning;if(s==L"not applicable")return TestState::NotApplicable;if(s==L"test not started"||s==L"skipped"||s==L"no test")return TestState::NotTested;if(s==L"testing in progress"||s==L"running")return TestState::Running;if(s==L"canceled"||s==L"cancelled"||s==L"canceled by device")return TestState::Canceled;if(s==L"timed out"||s==L"max time exceeded")return TestState::TimedOut;return TestState::Unavailable;}
bool terminal(TestState value){return value==TestState::Passed||value==TestState::Failed||value==TestState::Warning||value==TestState::NotApplicable;}
bool matchNames(const std::vector<TestFinding>& tests,const Profile& profile){if(tests.empty()||profile.expectedNativeNames.empty()||profile.expectedComponent.empty())return false;std::set<std::wstring> expected,actual;for(auto& item:profile.expectedNativeNames)expected.insert(lower(item));for(auto& item:tests){if(lower(profile.expectedComponent)==L"system"?item.component.empty():lower(item.component)!=lower(profile.expectedComponent))return false;if(!wdiag::optionalTemperature(profile,item))actual.insert(lower(item.name));}return expected==actual;} // Stability adds Temperature only when a sensor was read
bool owned(IXMLDOMNode* root,const Profile& profile,Findings& result){
 if(attr(root,L"schema")!=L"1")fail(L"Unsupported Waymark diagnostic result schema.");result.engine=attr(root,L"engine");if(result.engine!=L"Waymark diagnostics")fail(L"Unexpected diagnostic engine identity.");
 auto selected=child(root,L"Profile");if(profile.key.empty()||attr(selected.p,L"id")!=profile.key)fail(L"The diagnostic output belongs to a different selected profile.");result.description=profile.title;
 bool fullCoverage=true;std::set<std::wstring> seen;
 for(auto& node:children(selected.p,L"Test")){TestFinding finding;finding.component=attr(node.p,L"component");finding.name=attr(node.p,L"name");finding.resultRaw=attr(node.p,L"result");finding.errorCode=attr(node.p,L"error_code",false);finding.elapsedRaw=attr(node.p,L"elapsed_ms",false);if(!finding.elapsedRaw.empty())finding.elapsedRaw=finding.elapsedRaw==L"0"?L"<1 ms":finding.elapsedRaw+L" ms";finding.detail=text(node.p,L"Detail",false);finding.state=state(finding.resultRaw);if(!wdiag::optionalTemperature(profile,finding)&&attr(node.p,L"coverage",false)==L"partial")fullCoverage=false;if(!seen.insert(lower(finding.component)+L"/"+lower(finding.name)).second)fail(L"A diagnostic test result was duplicated.");result.tests.push_back(std::move(finding));}
 result.profileMatched=matchNames(result.tests,profile);
 if(result.tests.empty())fail(L"The engine returned no diagnostic test results.");
 result.overallRaw=std::any_of(result.tests.begin(),result.tests.end(),[](auto& item){return item.state==TestState::Failed;})?L"Failed":L"Results received";
 return fullCoverage;
}
void original(IXMLDOMNode* root,const Profile& profile,Findings& result){
 result.engine=L"Original PC-Doctor diagnostics";auto info=child(root,L"DiagInfo");auto declared=child(info.p,L"Tests");result.description=text(declared.p,L"Description");result.overallRaw=text(declared.p,L"Result");
 struct Identity{std::wstring name,component;};std::map<std::pair<unsigned,unsigned>,Identity> identities;
 for(auto& group:children(declared.p,L"MultiPassTestRun")){auto test=child(group.p,L"Test"),device=child(group.p,L"Device");number(attr(group.p,L"index"));auto key=std::make_pair(number(attr(device.p,L"index")),number(attr(test.p,L"index")));if(!identities.emplace(key,Identity{attr(test.p,L"name"),text(device.p,L"DeviceType")}).second)fail(L"A native test declaration was duplicated.");}
 std::set<std::wstring> seen;std::set<std::pair<unsigned,unsigned>> covered;
 for(auto& node:children(info.p,L"TestRun")){auto test=child(node.p,L"Test"),device=child(node.p,L"Device");TestFinding finding;finding.deviceIndex=number(attr(device.p,L"index"));finding.testIndex=number(attr(test.p,L"index"));finding.runIndex=number(attr(node.p,L"index"));auto key=std::make_pair(finding.deviceIndex,finding.testIndex);auto found=identities.find(key);if(found==identities.end())fail(L"The native output contains an undeclared test run.");finding.name=attr(test.p,L"name");finding.component=text(device.p,L"DeviceType");if(finding.name!=found->second.name||finding.component!=found->second.component)fail(L"Native diagnostic test identities disagree.");auto unique=std::to_wstring(finding.deviceIndex)+L"/"+std::to_wstring(finding.testIndex)+L"/"+std::to_wstring(finding.runIndex);if(!seen.insert(unique).second)fail(L"A native diagnostic run was duplicated.");covered.insert(key);finding.deviceName=text(device.p,L"Name",false);finding.hwLocator=text(device.p,L"HW_Locator",false);finding.osLocator=text(device.p,L"OS_Locator",false);finding.resultRaw=text(node.p,L"TestResult",false);finding.elapsedRaw=text(node.p,L"ElapsedTime",false);finding.errorCode=text(node.p,L"CustomerErrorCode",false);finding.state=state(finding.resultRaw);result.tests.push_back(std::move(finding));}
 result.profileMatched=!identities.empty()&&covered.size()==identities.size()&&matchNames(result.tests,profile);
 if(result.tests.empty())fail(L"The native engine returned no actual test findings. Review its raw status and log.");
}
}
const wchar_t* StateLabel(TestState value){switch(value){case TestState::Passed:return L"Passed";case TestState::Failed:return L"Failed";case TestState::Warning:return L"Warning";case TestState::NotTested:return L"Not tested";case TestState::Running:return L"In progress";case TestState::Canceled:return L"Canceled";case TestState::TimedOut:return L"Timed out";case TestState::NotApplicable:return L"Not applicable";default:return L"Unavailable";}}
Findings ParseNativeResults(const std::vector<unsigned char>& bytes,const Profile& profile,DWORD processExit){Findings result;
 try {auto xml=decode(bytes);Apartment apartment;if(FAILED(apartment.status))fail(L"The diagnostic XML worker could not initialize COM.");Com<IXMLDOMDocument2> document;require(CoCreateInstance(__uuidof(DOMDocument60),nullptr,CLSCTX_INPROC_SERVER,__uuidof(IXMLDOMDocument2),reinterpret_cast<void**>(&document.p)),L"The Windows XML reader is unavailable.");
 document.p->put_async(VARIANT_FALSE);document.p->put_validateOnParse(VARIANT_FALSE);document.p->put_resolveExternals(VARIANT_FALSE);VARIANT property{};property.vt=VT_BOOL;property.boolVal=VARIANT_TRUE;Bstr prohibit(L"ProhibitDTD");require(document.p->setProperty(prohibit.value,property),L"Cannot enforce safe XML parsing.");BSTR value=SysAllocStringLen(xml.data(),UINT(xml.size()));if(!value)fail(L"Not enough memory for diagnostic XML.");VARIANT_BOOL loaded=VARIANT_FALSE;HRESULT parsed=document.p->loadXML(value,&loaded);SysFreeString(value);if(FAILED(parsed)||loaded!=VARIANT_TRUE)fail(L"The diagnostic result XML could not be read.");Com<IXMLDOMElement> root;require(document.p->get_documentElement(&root.p),L"Diagnostic XML has no root.");if(!root.p)fail(L"Diagnostic XML has no root.");unsigned count=0;structure(root.p,1,count);
 bool fullCoverage=true;auto kind=name(root.p);if(kind==L"WaymarkDiagnostics")fullCoverage=owned(root.p,profile,result);else if(kind==L"diagLog")original(root.p,profile,result);else fail(L"This document is not diagnostic test output.");
 result.complete=result.profileMatched&&fullCoverage&&processExit==0&&std::all_of(result.tests.begin(),result.tests.end(),[&](auto& item){return wdiag::optionalTemperature(profile,item)||terminal(item.state);});
 }catch(const std::wstring& message){result.error=message;result.complete=false;result.profileMatched=false;}catch(...){result.error=L"The diagnostic result could not be processed.";result.complete=false;result.profileMatched=false;}
 return result;
}
std::wstring FormatReport(const Profile& profile,const RunOutput& run,const Findings& findings){std::wostringstream out;out<<L"WDIAG diagnostics\r\n"<<L"Profile: "<<profile.title<<L"\r\nEngine: "<<(findings.engine.empty()?profile.engine:findings.engine)<<L"\r\nCoverage: "<<profile.coverage<<L"\r\n";
 if(!run.detail.empty())out<<run.detail<<L"\r\n";out<<L"Engine exit: "<<run.processExit<<L"\r\n";if(!findings.error.empty())out<<L"Result status: "<<findings.error<<L"\r\n";if(!findings.profileMatched&&!findings.tests.empty())out<<L"The returned tests do not fully match the selected profile.\r\n";
 for(auto& test:findings.tests){out<<L"\r\n"<<test.component<<L" / "<<test.name<<L": "<<StateLabel(test.state)<<L"\r\nRaw result: "<<test.resultRaw<<L"\r\n";if(!test.elapsedRaw.empty())out<<L"Elapsed (reported): "<<test.elapsedRaw<<L"\r\n";if(!test.errorCode.empty())out<<L"Error: "<<test.errorCode<<L"\r\n";if(!test.detail.empty())out<<test.detail<<L"\r\n";}
 out<<L"\r\nResults apply only to the listed tests and tested memory coverage. No repairs or malware scans were run.\r\n";return report_privacy::redact(out.str());}
}
