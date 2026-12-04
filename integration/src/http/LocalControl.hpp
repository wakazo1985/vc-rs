#pragma once
// cpp-httplib is fetched verbatim at its pinned commit by the build workflow.
#include "httplib.h"
#include "../HotkeyState.hpp"
#include "control_page.hpp"
#include "DiagnosticBundle.hpp"
#include <atomic>
#include <mutex>
#include <thread>
#include <string>
#include <utility>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
namespace voicebank {
inline constexpr int kControlPort = 18765;
struct ControlCommand {
  enum Kind { None, Select, SaveKeys, SaveSettings } kind=None;
  int slot=0;
  HotkeyMapping keys=kDefaultHotkeys;
  httplib::Params settings;
};
// Bounded diagnostics: no audio callback accesses this object or the filesystem.
class DiagnosticLog {
  std::atomic<bool> enabled_{true};
  std::atomic<bool> diskError_{false}, diskLimit_{false};
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::string> history_, pending_;
  bool stopping_=false;
  uint64_t dropped_=0;
  std::thread writer_;
  static constexpr size_t kHistory=8192, kPending=2048, kBytes=8u*1024u*1024u;
  void Run() noexcept {
    try {
      const auto dir=std::filesystem::temp_directory_path()/"RVCRealtime"/"logs";
      std::filesystem::create_directories(dir);
      const auto stamp=std::chrono::system_clock::now().time_since_epoch().count();
      const auto path=dir/("diagnostics_"+std::to_string(stamp)+".log");
      std::ofstream file(path,std::ios::binary|std::ios::trunc);
      if(!file) diskError_.store(true);
      size_t bytes=0;
      for(;;){
        std::deque<std::string> batch;
        {
          std::unique_lock<std::mutex> lock(mutex_);
          wake_.wait_for(lock,std::chrono::milliseconds(500),[this]{return stopping_;});
          pending_.swap(batch);
          if(stopping_&&batch.empty())break;
        }
        for(const auto& row:batch){
          if(diskError_.load()||diskLimit_.load())continue;
          if(bytes+row.size()+1>kBytes){diskLimit_.store(true);continue;}
          file<<row<<'\n';bytes+=row.size()+1;
          if(!file)diskError_.store(true);
        }
        if(file){file.flush();if(!file)diskError_.store(true);}
      }
    }catch(...){diskError_.store(true);}
  }
public:
  DiagnosticLog(){try{writer_=std::thread([this]{Run();});}catch(...){diskError_.store(true);}}
  ~DiagnosticLog(){{std::lock_guard<std::mutex> lock(mutex_);stopping_=true;}wake_.notify_one();if(writer_.joinable())writer_.join();}
  bool Enabled()const noexcept{return enabled_.load(std::memory_order_relaxed);}
  void SetEnabled(bool value)noexcept{enabled_.store(value,std::memory_order_relaxed);}
  void Record(const std::string& message) noexcept {
    if(!Enabled())return;
    try{
      const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
      auto line=std::to_string(now)+" "+message.substr(0,4096);
      for(auto& ch:line)if(ch=='\r'||ch=='\n')ch=' ';
      std::lock_guard<std::mutex> lock(mutex_);
      if(history_.size()==kHistory)history_.pop_front();
      history_.push_back(line);
      if(pending_.size()==kPending){pending_.pop_front();++dropped_;}
      pending_.push_back(std::move(line));
    }catch(...){diskError_.store(true);}
  }
  std::string State(){
    std::lock_guard<std::mutex> lock(mutex_);
    return std::string("{\"enabled\":")+(Enabled()?"true":"false")+
      ",\"disk_error\":"+(diskError_.load()?"true":"false")+
      ",\"disk_limit\":"+(diskLimit_.load()?"true":"false")+
      ",\"recent_rows\":"+std::to_string(history_.size())+
      ",\"dropped_rows\":"+std::to_string(dropped_)+"}";
  }
  std::string Download(){
    std::lock_guard<std::mutex> lock(mutex_);
    std::string out="unix_epoch_ms event; recent 8192 rows; no raw audio\n";
    for(const auto& row:history_)out+=row+"\n";
    return out;
  }
};
class LocalControl {
  DiagnosticLog diagnostics;
  DiagnosticCapture* capture_=nullptr;
  std::mutex exportMutex_;
  std::string startSettings_;
  std::vector<std::string> workerPaths_;
  static std::string SettingsText(const httplib::Params& values){std::string out;for(const auto& kv:values)out+=kv.first+"="+kv.second+"\n";return out;}
  httplib::Server server;
  std::thread listener;
  std::mutex mutex;
  ControlCommand pending;
  bool applying=false;
  int selected=0, outputSlot=-1;
  bool switching=false, workerError=false;
  bool echo=false, hotkeyActive=false;
  uint32_t hotkeyError=0;
  HotkeyMapping keys=kDefaultHotkeys;
  std::string result="ready";
  httplib::Params settings;
  bool settingsPublished=false;
  uint64_t settingsId=0;
  std::string settingsOutcome="idle";
  int port=-1;
  bool socketOptionsOk=false;
  std::atomic<bool> listenerExited{false};
  uint64_t commandId=0, completedId=0;
  std::string completedResult="idle";
  std::string auditAudio;
  static bool ParseNumber(const std::string& s,int lo,int hi,int& out) {
    if(s.empty()||s.size()>2)return false;
    int n=0;for(char ch:s){if(ch<'0'||ch>'9')return false;n=n*10+ch-'0';}
    if(n<lo||n>hi)return false;out=n;return true;
  }
  void Queue(ControlCommand cmd,httplib::Response& res){
    std::lock_guard<std::mutex> lock(mutex);
    if(pending.kind!=ControlCommand::None||applying){res.status=409;res.set_content("busy","text/plain");return;}
    pending=std::move(cmd);result="pending";res.status=202;
    res.set_header("X-Control-Command-Id",std::to_string(++commandId));
    if(pending.kind==ControlCommand::SaveSettings){++settingsId;settingsOutcome="pending";res.set_content(std::to_string(settingsId),"text/plain");}
    else res.set_content("accepted","text/plain");
  }
public:
  explicit LocalControl(DiagnosticCapture* capture=nullptr):capture_(capture) {
    server.set_default_headers({{"Cache-Control","no-store"},{"X-Content-Type-Options","nosniff"},{"X-Frame-Options","DENY"}});
    server.set_payload_max_length(65536); // URL-encoded local paths and parameter values
    server.set_pre_routing_handler([this](const httplib::Request& req,httplib::Response& res){
      const std::string host="127.0.0.1:"+std::to_string(port);
      const auto origin=req.get_header_value("Origin");
      if(req.get_header_value("Host")!=host||(!origin.empty()&&origin!="http://"+host)||req.get_header_value("Sec-Fetch-Site")=="cross-site"){
        res.status=403;res.set_content("forbidden","text/plain");return httplib::Server::HandlerResponse::Handled;
      }
      return httplib::Server::HandlerResponse::Unhandled;
    });
    server.set_logger([this](const httplib::Request& req,const httplib::Response& res){
      if(req.method=="POST")diagnostics.Record("http "+req.method+" "+req.path.substr(0,128)+" status="+std::to_string(res.status));
    });
    server.Get("/diagnostics/state",[this](const auto&,auto& res){res.set_content(diagnostics.State(),"application/json");});
    server.Get("/diagnostics/capture",[this](const auto&,auto& res){
      if(!capture_){res.status=503;return;}res.set_content(capture_->State(),"application/json");
    });
    server.Post("/diagnostics/start",[this](const auto& req,auto& res){
      if(req.get_header_value("Origin")!="http://127.0.0.1:"+std::to_string(port)){res.status=403;return;}
      std::unique_lock<std::mutex> guard(exportMutex_,std::try_to_lock);
      if(!guard||!capture_||capture_->Active()){res.status=409;return;}
      {std::lock_guard<std::mutex> lock(mutex);startSettings_=SettingsText(settings);}
      if(!capture_->Start()){res.status=503;res.set_content("capture start failed","text/plain");return;}
      diagnostics.SetEnabled(true);diagnostics.Record("capture_start");
      res.set_content(capture_->State(),"application/json");
    });
    server.Post("/diagnostics/stop",[this](const auto& req,auto& res){
      if(req.get_header_value("Origin")!="http://127.0.0.1:"+std::to_string(port)){res.status=403;return;}
      std::unique_lock<std::mutex> guard(exportMutex_,std::try_to_lock);
      if(!guard||!capture_){res.status=409;return;}
      capture_->Stop();diagnostics.Record("capture_stop");res.set_content(capture_->State(),"application/json");
    });
    server.Get("/diagnostics/download",[this](const auto&,auto& res){
      std::unique_lock<std::mutex> guard(exportMutex_,std::try_to_lock);
      if(!guard||!capture_||capture_->Active()){res.status=409;res.set_content("stop recording before export","text/plain");return;}
      std::string current,python,root;std::vector<std::string> paths;
      {std::lock_guard<std::mutex> lock(mutex);current=SettingsText(settings);paths=workerPaths_;
       const auto p=settings.find("python"),r=settings.find("root");
       if(p!=settings.end())python=p->second;if(r!=settings.end())root=r->second;}
      const auto executable=python.empty()?(std::filesystem::u8path(root)/"runtime"/"python.exe"):std::filesystem::u8path(python);
      std::string zip,error;
      if(!BuildDiagnosticBundle(*capture_,executable,diagnostics.Download(),startSettings_,current,paths,zip,error)){
        res.status=503;res.set_content(error,"text/plain; charset=utf-8");return;
      }
      res.set_header("Content-Disposition","attachment; filename=RVC-diagnostics.zip");
      res.set_content(std::move(zip),"application/zip");
    });
    server.Post("/diagnostics/enable",[this](const auto& req,auto& res){
      if(req.get_header_value("Origin")!="http://127.0.0.1:"+std::to_string(port)){res.status=403;return;}
      int enabled=0;if(req.params.count("enabled")!=1||!ParseNumber(req.get_param_value("enabled"),0,1,enabled)){res.status=400;return;}
      diagnostics.SetEnabled(enabled!=0);res.set_content(diagnostics.State(),"application/json");
    });
    server.Get("/",[](const auto&,auto& res){res.set_redirect("/control.html");});
    server.Get("/control.html",[](const auto&,auto& res){res.set_content(kControlPage,"text/html; charset=utf-8");});
    // Dedicated same-origin pages use the existing selection queue, never GET mutations.
    const char* voicePages[]={"/original.html","/child.html","/girl.html","/male.html","/robot.html"};
    for(int slot=0;slot<5;++slot){
      server.Get(voicePages[slot],[slot](const auto&,auto& res){
        std::string html=R"HTML(<!doctype html><html lang="ja"><meta charset="utf-8"><title>VoiceBank</title><p id="state">切替要求中...</p><a href="/control.html">設定画面</a><script>
const slot=)HTML"+std::to_string(slot)+R"HTML(;
const state=document.getElementById('state');
async function selectVoice(){
  try {
    const response=await fetch('/select',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'slot='+slot});
    if(response.status!==202)throw Error('HTTP '+response.status);
    const id=response.headers.get('X-Control-Command-Id');
    if(!id)throw Error('受付番号なし');
    state.textContent='受付済み / 切替準備中';
    for(let i=0;i<240;i++){
      await new Promise(resolve=>setTimeout(resolve,500));
      const result=await fetch('/status',{cache:'no-store'});
      if(!result.ok)throw Error('HTTP '+result.status);
      const s=await result.json();
      if(s.command_id!==id)throw Error('別の操作が実行されました');
      if(s.completed_id===id&&s.completed_result!=='selected')throw Error(s.completed_result);
      if(s.completed_id===id&&s.worker_error&&slot!==0)throw Error('Workerエラー');
      if(s.completed_id===id&&s.selected===slot&&s.output_slot===slot&&!s.switching){
        state.textContent='切替完了';return;
      }
    }
    state.textContent='切替完了未確認。設定画面をご確認ください。';
  }catch(error){state.textContent='切替未確認: '+error.message;}
}
selectVoice();
</script></html>)HTML";
        res.set_content(html,"text/html; charset=utf-8");
      });
    }
    server.Get("/status",[this](const auto&,auto& res){
      std::lock_guard<std::mutex> lock(mutex);
      std::string json="{\"selected\":"+std::to_string(selected)+",\"echo\":"+(echo?"true":"false")+",\"keys\":[";
      for(unsigned i=0;i<keys.size();++i){if(i)json+=",";json+=std::to_string(keys[i]);}
      json+="],\"pending\":";json+=(pending.kind!=ControlCommand::None||applying)?"true":"false";
      json+=",\"output_slot\":"+std::to_string(outputSlot)+",\"switching\":"+(switching?"true":"false");
      json+=",\"worker_error\":";json+=(workerError?"true":"false");
      json+=",\"hotkey_active\":";json+=(hotkeyActive?"true":"false");
      json+=",\"hotkey_error\":"+std::to_string(hotkeyError);
      json+=",\"command_id\":\""+std::to_string(commandId)+"\",\"completed_id\":\""+std::to_string(completedId)+"\",\"completed_result\":\""+completedResult+"\"";
      json+=",\"audit_audio\":\""+auditAudio+"\"";
      json+=",\"result\":\""+result+"\"}";res.set_content(json,"application/json");
    });
    server.Post("/select",[this](const auto& req,auto& res){
      ControlCommand c;c.kind=ControlCommand::Select;
      if(req.params.count("slot")!=1||!ParseNumber(req.get_param_value("slot"),0,4,c.slot)){res.status=400;return;}
      Queue(c,res);
    });
    server.Post("/keys",[this](const auto& req,auto& res){
      ControlCommand c;c.kind=ControlCommand::SaveKeys;
      for(unsigned i=0;i<c.keys.size();++i){auto name="k"+std::to_string(i);if(req.params.count(name)!=1||!ParseNumber(req.get_param_value(name),1,24,c.keys[i])){res.status=400;return;}}
      if(!ValidHotkeys(c.keys)){res.status=400;return;}Queue(c,res);
    });
    // Use the same pinned httplib form encoding as its Client::Post implementation.
    server.Get("/settings",[this](const auto&,auto& res){
      std::lock_guard<std::mutex> lock(mutex);
      if(!settingsPublished){res.status=503;return;}
      auto values=settings;values.emplace("save_id",std::to_string(settingsId));values.emplace("save_state",settingsOutcome);
      res.set_content(httplib::detail::params_to_query_str(values),"application/x-www-form-urlencoded");
    });
    server.Post("/settings",[this](const auto& req,auto& res){
      // Unlike the existing Tanuesa select endpoint, settings can change executable
      // paths. Accept only same-origin browser requests, not cross-site forms.
      if(req.get_header_value("Origin")!="http://127.0.0.1:"+std::to_string(port)){res.status=403;return;}
      // Reject ambiguous fields before accepting an operation. Params is a multimap.
      for(const auto& item:req.params){if(req.params.count(item.first)!=1){res.status=400;return;}}
      ControlCommand c;c.kind=ControlCommand::SaveSettings;c.settings=req.params;
      Queue(std::move(c),res);
    });
    // Never silently fall back to another port. On Windows do not allow
    // another listener to take over the local control endpoint.
    server.set_socket_options([this](socket_t sock){
#if defined(_WIN32)
      socketOptionsOk=httplib::set_socket_opt(sock,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,1);
#else
      socketOptionsOk=httplib::set_socket_opt(sock,SOL_SOCKET,SO_REUSEADDR,1);
#endif
    });
    if(server.bind_to_port("127.0.0.1",kControlPort) && socketOptionsOk){
      port=kControlPort;
      try {
        listener=std::thread([this]{
          try { server.listen_after_bind(); }
          catch (...) { server.stop(); }
          listenerExited.store(true);
        });
      } catch (...) {
        server.stop();listenerExited.store(true);
      }
    }else{
      server.stop();
    }
  }
  ~LocalControl(){server.stop();if(listener.joinable())listener.join();}
  void PublishDiagnosticPaths(std::vector<std::string> paths){std::lock_guard<std::mutex> lock(mutex);workerPaths_=std::move(paths);}
  std::string DiagnosticText(){return diagnostics.Download();}
  bool DiagnosticsEnabled()const noexcept{return diagnostics.Enabled();}
  void RecordDiagnostic(const std::string& line)noexcept{diagnostics.Record(line);}
  int Port()const{return listenerExited.load()?-1:port;}
  std::string URL()const{return Port()>0?"http://127.0.0.1:"+std::to_string(port)+"/control.html":
    "Control unavailable: 127.0.0.1:"+std::to_string(kControlPort)+(listenerExited.load()?" (listener stopped)":" (bind failed)");}
  ControlCommand Take(){
    std::lock_guard<std::mutex> lock(mutex);
    if(applying)return {};
    auto c=std::move(pending);pending={};applying=c.kind!=ControlCommand::None;return c;
  }
  void Publish(int slot,bool held,const HotkeyMapping& mapping,const char* outcome,
               int audible=-1,bool transitioning=false,bool failed=false,
               bool keyActive=false,uint32_t keyError=0,std::string audioAudit={}){
    std::lock_guard<std::mutex> lock(mutex);
    selected=slot;echo=held;keys=mapping;outputSlot=audible;switching=transitioning;workerError=failed;
    hotkeyActive=keyActive;hotkeyError=keyError;auditAudio=std::move(audioAudit);
    if(outcome&&applying){result=outcome;completedId=commandId;completedResult=result;applying=false;
      if(result=="settings_saved"||result=="settings_failed")settingsOutcome=result;
    }
  }
  void PublishSettings(httplib::Params values){
    std::lock_guard<std::mutex> lock(mutex);
    settings=std::move(values);settingsPublished=true;
  }
  LocalControl(const LocalControl&)=delete;
  LocalControl& operator=(const LocalControl&)=delete;
};
}
