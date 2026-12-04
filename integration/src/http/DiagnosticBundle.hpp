#pragma once
#include "DiagnosticCapture.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#endif
namespace voicebank {
inline bool WriteDiagnosticText(const std::filesystem::path& path,const std::string& data){
  std::ofstream f(path,std::ios::binary|std::ios::trunc);f.write(data.data(),static_cast<std::streamsize>(data.size()));f.flush();return bool(f);
}
inline bool CopyDiagnosticTail(const std::filesystem::path& from,const std::filesystem::path& to){
  std::ifstream src(from,std::ios::binary|std::ios::ate);if(!src)return false;
  const auto end=src.tellg();if(end<0)return false;
  const auto size=std::min<std::streamoff>(static_cast<std::streamoff>(end),2*1024*1024);
  src.seekg(-size,std::ios::end);
  std::string data(static_cast<size_t>(size),'\0');
  if(size&&!src.read(data.data(),size))return false;
  return WriteDiagnosticText(to,data);
}
// Standard-library Python zipfile: use the existing configured runtime, no
// new dependencies, no console, no shell, no network, only explicit export.
inline bool DiagnosticZip(const std::filesystem::path& python,const std::filesystem::path& dir){
#if defined(_WIN32)
  if(!std::filesystem::is_regular_file(python))return false;
  const std::wstring script=LR"PY(import sys,platform,pathlib,zipfile,importlib.metadata as m
p=pathlib.Path('.')
info=['python='+sys.version,'executable='+sys.executable,'platform='+platform.platform(),'machine='+platform.machine()]
for name in ('torch','torchaudio','faiss-cpu','librosa','transformers'):
 try: info.append(name+'='+m.version(name))
 except m.PackageNotFoundError: info.append(name+'=not installed')
(p/'environment.txt').write_text('\n'.join(info)+'\nGPU/backend: see worker process log; no hardware probe was started by export.\n',encoding='utf-8')
with zipfile.ZipFile('diagnostics.zip','w',zipfile.ZIP_DEFLATED,compresslevel=1) as z:
 for f in sorted(p.iterdir()):
  if f.is_file() and f.name!='diagnostics.zip': z.write(f,f.name)
)PY";
  std::wstring cmd=L"\""+python.wstring()+L"\" -I -B -c \""+script+L"\"";
  STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
  if(!CreateProcessW(python.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,dir.c_str(),&si,&pi))return false;
  CloseHandle(pi.hThread);
  const DWORD wait=WaitForSingleObject(pi.hProcess,60000);
  DWORD code=1;
  if(wait==WAIT_OBJECT_0)GetExitCodeProcess(pi.hProcess,&code);
  else{TerminateProcess(pi.hProcess,1);WaitForSingleObject(pi.hProcess,5000);}
  CloseHandle(pi.hProcess);
  return wait==WAIT_OBJECT_0&&code==0&&std::filesystem::is_regular_file(dir/"diagnostics.zip");
#else
  (void)python;(void)dir;return false;
#endif
}
inline bool BuildDiagnosticBundle(DiagnosticCapture& capture,const std::filesystem::path& python,
 const std::string& diagnostics,const std::string& startSettings,const std::string& currentSettings,
 const std::vector<std::string>& workerPaths,std::string& zip,std::string& error){
  try{
    const auto base=std::filesystem::temp_directory_path()/"RVCRealtime";
    std::filesystem::create_directories(base);
    const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir=base/("diagnostic_export_"+std::to_string(stamp));
    if(!std::filesystem::create_directory(dir)){error="temporary directory unavailable";return false;}
    struct Cleanup{std::filesystem::path p;~Cleanup(){std::error_code ec;std::filesystem::remove_all(p,ec);}} cleanup{dir};
    if(!capture.Export(dir)){error="stop recording and capture audio before export";return false;}
    if(!WriteDiagnosticText(dir/"diagnostics.log",diagnostics)||
       !WriteDiagnosticText(dir/"settings_start.txt",startSettings)||
       !WriteDiagnosticText(dir/"settings_export.txt",currentSettings)){error="diagnostic file write failed";return false;}
    std::string manifest="Current plugin instance only; up to 16 launches; last 2 MiB per existing log.\n";
    for(size_t i=0;i<workerPaths.size();++i){
      for(const auto* suffix:{".process.log",".log"}){
        const auto name="worker_"+std::to_string(i)+suffix;
        const bool copied=CopyDiagnosticTail(std::filesystem::u8path(workerPaths[i]+suffix),dir/name);
        manifest+=name+(copied?" included\n":" not available\n");
      }
    }
    if(workerPaths.empty())manifest+="No worker launched yet, or no path published.\n";
    if(!WriteDiagnosticText(dir/"worker_logs.txt",manifest)){error="manifest write failed";return false;}
    if(!DiagnosticZip(python,dir)){error="bundled Python ZIP export failed";return false;}
    std::ifstream f(dir/"diagnostics.zip",std::ios::binary|std::ios::ate);
    if(!f){error="ZIP read failed";return false;}
    const auto size=f.tellg();
    if(size<=0||size>160*1024*1024){error="ZIP size invalid";return false;}
    zip.resize(static_cast<size_t>(size));f.seekg(0);
    if(!f.read(zip.data(),static_cast<std::streamsize>(zip.size()))){error="ZIP read failed";return false;}
    return true;
  }catch(...){error="diagnostic export exception";return false;}
}
}
