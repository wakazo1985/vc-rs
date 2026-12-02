#include "SetupConfig.hpp"
#include <iostream>
int main(){
  using namespace setup;
  try{
    auto base=temporary(fs::temp_directory_path(),L"rvct");
    fs::remove(base);fs::create_directory(base);
    struct Delete{fs::path p;~Delete(){std::error_code ec;fs::remove_all(p,ec);}} cleanup{base};
    const auto package=base/L"音声 test";
    const auto ini=base/L"settings.ini";
    auto file=[](const fs::path& path){fs::create_directories(path.parent_path());std::ofstream f(path,std::ios::binary);f<<"fixture";};
    file(package/L"RVC/runtime/python.exe");file(package/L"RVC/assets/hubert_base/pytorch_model.bin");file(package/L"RVC/assets/rmvpe/rmvpe.pt");
    for(auto name:{L"Roo",L"D",L"Russell",L"Joyca"}){
      file(package/L"RVC/models"/name/L"model.pth");file(package/L"RVC/models"/name/L"model.index");
    }
    {std::ofstream f(ini);f<<"[Hotkeys]\nOriginal=3\n[Other]\nValue=retained\n[Paths]\nRvcRoot=old\n";}
    auto backup=configure(package,ini);
    require(fs::is_regular_file(backup),"Backup missing");
    require(GetPrivateProfileIntW(L"Hotkeys",L"Original",0,ini.c_str())==3,"Hotkey lost");
    wchar_t data[100]{};
    GetPrivateProfileStringW(L"Other",L"Value",L"",data,100,ini.c_str());
    require(std::wstring(data)==L"retained","Other setting lost");
    for(const auto& [k,v]:paths(package)){
      std::vector<wchar_t> b(32768);
      GetPrivateProfileStringW(L"Paths",k.c_str(),L"",b.data(),32768,ini.c_str());
      require(std::wstring(b.data())==v.wstring(),"Unicode path mismatch");
    }
    auto read=[](const fs::path& p){std::ifstream f(p,std::ios::binary);return std::string(std::istreambuf_iterator<char>(f),{});};
    const auto saved=read(ini);
    fs::remove(package/L"RVC/models/D/model.index");
    bool failed=false;try{configure(package,ini);}catch(...){failed=true;}
    require(failed&&read(ini)==saved,"Invalid package changed settings");
    file(package/L"RVC/models/D/model.index");
    const auto second=configure(package,ini);
    require(second!=backup&&read(second)==saved,"Second backup mismatch");
    const auto fresh=base/L"fresh.ini";
    require(configure(package,fresh).empty()&&fs::exists(fresh),"Fresh setup failed");
    std::cout<<"Unicode paths, backups, retained settings, missing-asset guard and fresh setup passed\n";return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
