#pragma once
#define NOMINMAX
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>
namespace setup {
namespace fs=std::filesystem;
inline void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
inline fs::path temporary(const fs::path& dir,const wchar_t* prefix){
  wchar_t name[MAX_PATH]{};
  require(GetTempFileNameW(dir.c_str(),prefix,0,name)!=0,"Cannot create temporary settings file");
  return name;
}
struct Cleanup{fs::path path;~Cleanup(){if(!path.empty())DeleteFileW(path.c_str());}};
inline void unicodeFile(const fs::path& file,const fs::path& previous){
  std::vector<char> bytes;
  if(fs::exists(previous)){
    std::ifstream in(previous,std::ios::binary);
    require(bool(in),"Cannot read previous settings");
    bytes.assign(std::istreambuf_iterator<char>(in),{});
    require(!in.bad(),"Cannot read previous settings");
  }
  std::ofstream out(file,std::ios::binary|std::ios::trunc);
  require(bool(out),"Cannot write new settings");
  if(bytes.size()>=2&&(unsigned char)bytes[0]==255&&(unsigned char)bytes[1]==254){
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
  }else{
    require(!(bytes.size()>=2&&(unsigned char)bytes[0]==254&&(unsigned char)bytes[1]==255),"Unsupported settings encoding");
    bool utf8=bytes.size()>=3&&(unsigned char)bytes[0]==239&&(unsigned char)bytes[1]==187&&(unsigned char)bytes[2]==191;
    int skip=utf8?3:0;int count=static_cast<int>(bytes.size())-skip;
    const wchar_t bom=0xfeff;out.write(reinterpret_cast<const char*>(&bom),sizeof(bom));
    if(count>0){
      UINT cp=utf8?CP_UTF8:CP_ACP;
      int n=MultiByteToWideChar(cp,utf8?MB_ERR_INVALID_CHARS:0,bytes.data()+skip,count,nullptr,0);
      require(n>0,"Cannot decode previous settings");
      std::wstring wide(n,L'\0');
      require(MultiByteToWideChar(cp,utf8?MB_ERR_INVALID_CHARS:0,bytes.data()+skip,count,wide.data(),n)==n,"Cannot decode previous settings");
      out.write(reinterpret_cast<const char*>(wide.data()),static_cast<std::streamsize>(wide.size()*sizeof(wchar_t)));
    }
  }
  out.close();require(bool(out),"Cannot finish settings file");
}
inline std::vector<std::pair<std::wstring,fs::path>> paths(const fs::path& package){
  const auto root=fs::absolute(package/L"RVC");
  const auto python=root/L"runtime"/L"python.exe";
  require(fs::is_regular_file(python),"RVC/runtime/python.exe is missing");
  require(fs::is_regular_file(root/L"assets"/L"hubert_base"/L"pytorch_model.bin"),"HuBERT is missing");
  require(fs::is_regular_file(root/L"assets"/L"rmvpe"/L"rmvpe.pt"),"RMVPE is missing");
  std::vector<std::pair<std::wstring,fs::path>> values{{L"RvcRoot",root},{L"PythonPath",python}};
  const wchar_t* names[]={L"Roo",L"D",L"Russell",L"Joyca"};
  for(int i=0;i<4;++i){
    auto folder=root/L"models"/names[i];auto model=folder/L"model.pth";auto index=folder/L"model.index";
    require(fs::is_regular_file(model)&&fs::is_regular_file(index),"A PTH or INDEX file is missing");
    values.emplace_back(L"ModelPath"+std::to_wstring(i+1),model);
    values.emplace_back(L"IndexPath"+std::to_wstring(i+1),index);
  }
  return values;
}
inline fs::path configure(const fs::path& package,const fs::path& ini){
  auto values=paths(package); // validate every asset before touching any settings
  fs::create_directories(ini.parent_path());
  auto stage=temporary(ini.parent_path(),L"rvc");
  Cleanup cleanup{stage};
  unicodeFile(stage,ini);
  for(const auto& [key,value]:values)
    require(WritePrivateProfileStringW(L"Paths",key.c_str(),value.c_str(),stage.c_str())!=FALSE,"Cannot save a model path");
  WritePrivateProfileStringW(nullptr,nullptr,nullptr,stage.c_str());
  for(const auto& [key,value]:values){
    std::vector<wchar_t> check(32768,L'\0');
    GetPrivateProfileStringW(L"Paths",key.c_str(),L"",check.data(),static_cast<DWORD>(check.size()),stage.c_str());
    require(std::wstring(check.data())==value.wstring(),"Saved path verification failed");
  }
  fs::path backup;
  if(fs::exists(ini)){
    backup=temporary(ini.parent_path(),L"bak");
    Cleanup removePlaceholder{backup};
    auto named=backup;named+=L".bak";
    require(CopyFileW(ini.c_str(),named.c_str(),TRUE)!=FALSE,"Cannot back up previous settings");
    backup=named;
  }
  require(MoveFileExW(stage.c_str(),ini.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE,"Cannot replace settings; close Wave Link and retry");
  cleanup.path.clear();
  return backup;
}
}
