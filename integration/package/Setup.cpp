#include "SetupConfig.hpp"
#include <shlobj.h>
#include <shellapi.h>
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
  using namespace setup;
  try {
    std::vector<wchar_t> exe(32768,L'\0');
    auto n=GetModuleFileNameW(nullptr,exe.data(),static_cast<DWORD>(exe.size()));
    require(n>0&&n<exe.size(),"Cannot locate Setup.exe");
    const auto package=fs::path(exe.data()).parent_path();
    paths(package);
    wchar_t local[MAX_PATH]{};
    require(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,local)),"Cannot locate Local AppData");
    const auto ini=fs::path(local)/L"RVCRealtime"/L"settings.ini";
    std::wstring question=L"Wave Link を完全に終了してから「はい」を押してください。\n\n同梱の4モデルとPythonの場所を自動設定します。ショートカットなど、Paths以外の既存設定は維持します。";
    if(fs::exists(ini))question+=L"\n既存設定ファイルのバックアップを作成します。";
    question+=L"\n\n設定先:\n"+ini.wstring();
    if(MessageBoxW(nullptr,question.c_str(),L"VoiceBank セットアップ",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return 0;
    const auto backup=configure(package,ini);
    std::wstring done=L"設定が完了しました。\n\nVST3が未導入の場合は、VST3フォルダのRVCRealtime.vst3を、Wave LinkのVST3フォルダへエクスプローラーでコピーしてください。\n既に同じ版を導入済みの場合はコピー不要です。\n\nWave Linkを起動してください。コマンド入力は不要です。";
    if(!backup.empty())done+=L"\n\nバックアップ:\n"+backup.wstring();
    MessageBoxW(nullptr,done.c_str(),L"VoiceBank 設定完了",MB_OK|MB_ICONINFORMATION);
    if(fs::is_directory(package/L"VST3"))
      ShellExecuteW(nullptr,L"open",(package/L"VST3").c_str(),nullptr,nullptr,SW_SHOWNORMAL);
    return 0;
  }catch(const std::exception& e){
    std::wstring detail;for(const unsigned char ch:std::string(e.what()))detail+=wchar_t(ch);
    const std::wstring msg=L"設定できませんでした。\nZIPをすべて解凍し、Setup.exeをRVCフォルダと同じ場所に置いてください。\n\n"+detail;
    MessageBoxW(nullptr,msg.c_str(),L"VoiceBank エラー",MB_OK|MB_ICONERROR);
    return 1;
  }
}
