#pragma once
// Path rule shared by the cores that delete: WayFix and WayClean.
#include <cwctype>
#include <string>
namespace pathrules {
// Delete targets must be absolute and deeper than a drive root ("C:\Fake" ok; "", "C:\", relative or %VAR% paths refused).
// Also refused: any "." or ".." segment ("C:\." is the drive root), the \\?\ and \\.\ prefixes (they skip normalisation) and
// the characters | * ? " < > (never valid in a name). A network path needs a folder below its share (\\server\share\folder).
inline bool safeDir(std::wstring p){while(!p.empty()&&p.back()==L'\\')p.pop_back();if(p.compare(0,4,L"\\\\?\\")==0||p.compare(0,4,L"\\\\.\\")==0)return false;
 if(p.find_first_of(L"|*?\"<>")!=std::wstring::npos)return false;
 size_t parts=0;
 for(size_t at=0;;){const auto cut=p.find_first_of(L"\\/",at);const auto len=cut==std::wstring::npos?p.size()-at:cut-at;
  if(p.compare(at,len,L"..")==0||p.compare(at,len,L".")==0)return false;parts+=len>0;if(cut==std::wstring::npos)break;at=cut+1;}
 return (p.size()>3&&iswalpha(p[0])&&p[1]==L':'&&p[2]==L'\\')||(p.size()>2&&p[0]==L'\\'&&p[1]==L'\\'&&parts>=3);}
}
