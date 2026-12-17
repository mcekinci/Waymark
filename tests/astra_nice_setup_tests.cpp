#define FAST_UI_TEST
#include "../src/fast_bootstrap.cpp"
#include <cstdio>

int wmain(int argc,wchar_t** argv){
 setup::removing=true;native=sizeof(void*)==8?2:1;setup::root=L"C:\\Fixture\\Waymark";
 if(argc>1&&!wcscmp(argv[1],L"--preview")){
  if(!setup::Build())return 1;
  EnableWindow(setup::primary,FALSE);
  ShowWindow(setup::win,SW_SHOWNORMAL);
  MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){
   if(!IsDialogMessageW(setup::win,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
  }
  return 0;
 }
 if(!setup::Build())return 1;
 wchar_t checkbox[100]{},note[100]{};
 GetDlgItemTextW(setup::win,35,checkbox,_countof(checkbox));
 GetDlgItemTextW(setup::win,37,note,_countof(note));
 const bool ok=!wcscmp(checkbox,L"Also forget Waymark settings and saved folder locations")&&
               !wcscmp(note,L"Findings, repair history and downloaded driver packs are kept.");
 DestroyWindow(setup::win);ui::cleanup();
 if(!ok)std::puts("Uninstall should describe the settings removal and retained records.");
 return ok?0:1;
}
