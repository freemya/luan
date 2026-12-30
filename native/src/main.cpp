#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>
#include <thread>
#include <fstream>
#include <algorithm>
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
namespace {
constexpr int ID_PATH=1001, ID_BROWSE=1002, ID_SCAN=1003, ID_CANCEL=1004, ID_LIST=1005, ID_STATUS=1006, ID_PROGRESS=1007, ID_TABS=1008;
constexpr UINT WM_SCAN_BATCH=WM_APP+1, WM_SCAN_DONE=WM_APP+2, WM_SCAN_PROGRESS=WM_APP+3;
HWND g_main{},g_path{},g_list{},g_status{},g_progress{},g_tabs{};
std::atomic_bool g_cancel{false}; std::thread g_worker; bool g_scanning=false;
std::wstring widen(const std::string& s) {
 if(s.empty()) return {}; int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
 if(n<=0) return std::wstring(s.begin(),s.end()); std::wstring out(n,L'\0');
 MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),out.data(),n); return out;
}
void setStatus(const wchar_t* s){SetWindowTextW(g_status,s);}
void layout(HWND h){
 RECT r{};GetClientRect(h,&r);int w=r.right,ht=r.bottom;
 MoveWindow(g_path,12,12,std::max(100,w-310),28,TRUE);
 MoveWindow(GetDlgItem(h,ID_BROWSE),w-290,12,86,28,TRUE);
 MoveWindow(GetDlgItem(h,ID_SCAN),w-196,12,92,28,TRUE);
 MoveWindow(GetDlgItem(h,ID_CANCEL),w-102,12,90,28,TRUE);
 MoveWindow(g_tabs,12,50,w-24,ht-100,TRUE);
 MoveWindow(g_list,20,82,w-40,ht-145,TRUE);
 MoveWindow(g_progress,12,ht-40,w-150,20,TRUE);
 MoveWindow(g_status,w-128,ht-43,116,26,TRUE);
}
void addColumn(){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.pszText=const_cast<LPWSTR>(L"识别到的字符串");c.cx=700;ListView_InsertColumn(g_list,0,&c);}
void postBatch(std::vector<std::wstring>* p){if(!p->empty())PostMessageW(g_main,WM_SCAN_BATCH,0,(LPARAM)p);else delete p;}
void scanWorker(std::wstring path){
 auto batch=new std::vector<std::wstring>();std::ifstream f(path,std::ios::binary);
 if(!f){batch->push_back(L"[错误] 无法打开文件");postBatch(batch);PostMessageW(g_main,WM_SCAN_DONE,0,0);return;}
 constexpr size_t CHUNK=1024*1024;std::vector<char> buf(CHUNK);std::string run;
 f.seekg(0,std::ios::end);uint64_t total=(uint64_t)f.tellg();f.seekg(0);uint64_t done=0;
 while(f&&!g_cancel.load()){
  f.read(buf.data(),(std::streamsize)buf.size());size_t got=(size_t)f.gcount();if(!got)break;done+=got;
  for(size_t i=0;i<got;++i){unsigned char ch=(unsigned char)buf[i];
   if(ch>=32&&ch<=126){if(run.size()<8192)run.push_back((char)ch);}
   else {if(run.size()>=4){batch->push_back(widen(run));if(batch->size()>=500){postBatch(batch);batch=new std::vector<std::wstring>();}}run.clear();}
  }
  if(total)PostMessageW(g_main,WM_SCAN_PROGRESS,(WPARAM)((done*100)/total),0);
 }
 if(run.size()>=4&&!g_cancel.load())batch->push_back(widen(run));postBatch(batch);
 PostMessageW(g_main,WM_SCAN_DONE,g_cancel.load()?1:0,0);
}
void startScan(){
 if(g_scanning)return;wchar_t path[32768]{};GetWindowTextW(g_path,path,32768);
 if(!path[0]){setStatus(L"请先选择文件");return;}
 if(g_worker.joinable())g_worker.join();ListView_DeleteAllItems(g_list);
 g_cancel=false;g_scanning=true;EnableWindow(GetDlgItem(g_main,ID_SCAN),FALSE);
 setStatus(L"正在扫描...");SendMessageW(g_progress,PBM_SETPOS,0,0);g_worker=std::thread(scanWorker,std::wstring(path));
}
LRESULT CALLBACK WndProc(HWND h,UINT m,WPARAM w,LPARAM l){
 switch(m){
 case WM_CREATE:{
  g_main=h;g_path=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,0,0,0,0,h,(HMENU)ID_PATH,nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"选择 EXE/DLL",WS_CHILD|WS_VISIBLE,0,0,0,0,h,(HMENU)ID_BROWSE,nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"扫描字符串",WS_CHILD|WS_VISIBLE,0,0,0,0,h,(HMENU)ID_SCAN,nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"取消扫描",WS_CHILD|WS_VISIBLE,0,0,0,0,h,(HMENU)ID_CANCEL,nullptr,nullptr);
  g_tabs=CreateWindowW(WC_TABCONTROLW,L"",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,0,0,0,0,h,(HMENU)ID_TABS,nullptr,nullptr);
  TCITEMW ti{};ti.mask=TCIF_TEXT;ti.pszText=const_cast<LPWSTR>(L"多语言字符串");TabCtrl_InsertItem(g_tabs,0,&ti);
  ti.pszText=const_cast<LPWSTR>(L"运行行为（迁移中）");TabCtrl_InsertItem(g_tabs,1,&ti);
  ti.pszText=const_cast<LPWSTR>(L"游戏 OCR（迁移中）");TabCtrl_InsertItem(g_tabs,2,&ti);
  g_list=CreateWindowExW(WS_EX_CLIENTEDGE,WC_LISTVIEWW,L"",WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_SINGLESEL,0,0,0,0,h,(HMENU)ID_LIST,nullptr,nullptr);
  ListView_SetExtendedListViewStyle(g_list,LVS_EX_FULLROWSELECT|LVS_EX_GRIDLINES);addColumn();
  g_progress=CreateWindowW(PROGRESS_CLASSW,L"",WS_CHILD|WS_VISIBLE,0,0,0,0,h,(HMENU)ID_PROGRESS,nullptr,nullptr);
  g_status=CreateWindowW(L"STATIC",L"就绪",WS_CHILD|WS_VISIBLE|SS_RIGHT,0,0,0,0,h,(HMENU)ID_STATUS,nullptr,nullptr);
  layout(h);return 0;}
 case WM_SIZE:layout(h);return 0;
 case WM_COMMAND:
  if(LOWORD(w)==ID_BROWSE){wchar_t file[32768]{};OPENFILENAMEW ofn{};ofn.lStructSize=sizeof(ofn);ofn.hwndOwner=h;
   ofn.lpstrFilter=L"可执行文件 (*.exe;*.dll)\0*.exe;*.dll\0所有文件 (*.*)\0*.*\0";ofn.lpstrFile=file;ofn.nMaxFile=32768;ofn.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST;
   if(GetOpenFileNameW(&ofn))SetWindowTextW(g_path,file);
  }else if(LOWORD(w)==ID_SCAN)startScan();else if(LOWORD(w)==ID_CANCEL&&g_scanning){g_cancel=true;setStatus(L"正在取消...");}return 0;
 case WM_SCAN_PROGRESS:SendMessageW(g_progress,PBM_SETPOS,w,0);return 0;
 case WM_SCAN_BATCH:{auto rows=(std::vector<std::wstring>*)l;for(const auto& s:*rows){LVITEMW it{};it.mask=LVIF_TEXT;it.iItem=ListView_GetItemCount(g_list);it.pszText=const_cast<LPWSTR>(s.c_str());ListView_InsertItem(g_list,&it);}delete rows;return 0;}
 case WM_SCAN_DONE:if(g_worker.joinable())g_worker.join();g_scanning=false;EnableWindow(GetDlgItem(h,ID_SCAN),TRUE);setStatus(w?L"已取消":L"扫描完成");return 0;
 case WM_CLOSE:g_cancel=true;if(g_worker.joinable())g_worker.join();DestroyWindow(h);return 0;
 case WM_DESTROY:PostQuitMessage(0);return 0;
 }return DefWindowProcW(h,m,w,l);
}
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR,int show){
 INITCOMMONCONTROLSEX icc{sizeof(icc),ICC_WIN95_CLASSES|ICC_PROGRESS_CLASS|ICC_TAB_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&icc);
 WNDCLASSW wc{};wc.lpfnWndProc=WndProc;wc.hInstance=inst;wc.lpszClassName=L"LuanNativeWindow";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);
 if(!RegisterClassW(&wc))return 1;HWND h=CreateWindowExW(0,wc.lpszClassName,L"Luan Runtime Inspector — Native C++",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,1080,720,nullptr,nullptr,inst,nullptr);
 if(!h)return 2;ShowWindow(h,show);UpdateWindow(h);MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}return (int)msg.wParam;
}
