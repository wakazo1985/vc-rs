#pragma once
// cpp-httplib is fetched verbatim at its pinned commit by the build workflow.
#include "httplib.h"
#include "../HotkeyState.hpp"
#include "control_page.hpp"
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
#include <algorithm>
#include <vector>
namespace voicebank {
inline constexpr int kControlPort = 18765;
struct ControlCommand {
  enum Kind { None, Select, SaveKeys, SaveSettings } kind=None;
  int slot=0;
  HotkeyMapping keys=kDefaultHotkeys;
  httplib::Params settings;
};
// Always-on bounded history. The audio callback only updates atomics.
// Disk writes and rotation happen exclusively on the writer thread.
class DiagnosticLog {
  std::atomic<bool> diskError_{false},retentionError_{false};
  std::mutex mutex_,exportMutex_;
  std::condition_variable wake_;
  std::deque<std::string> history_,pending_;
  bool stopping_=false;
  uint64_t dropped_=0;
  std::thread writer_;
  static constexpr size_t kHistory=8192,kPending=2048,kBytes=8u*1024u*1024u;
  // Keep eight historical diagnostic files in addition to the current four.
  // Only our exact filename pattern is eligible; never remove Worker logs.
  static bool Prune(const std::filesystem::path& dir,const std::string& prefix) {
    std::vector<std::filesystem::directory_entry> old;
    for(const auto& e:std::filesystem::directory_iterator(dir)){
      if(!e.is_regular_file())continue;
      const auto n=e.path().filename().string();
      if(n.rfind("diagnostics_",0)!=0||n.rfind(prefix,0)==0||n.size()<19||
          n.substr(n.size()-4)!=".log")continue;
      const auto token=n.substr(12,n.size()-16);
      const auto split=token.find('_');
      if(split==std::string::npos||split==0||split+2!=token.size()||
         token.back()<'0'||token.back()>'3')continue;
      if(token.substr(0,split).find_first_not_of("0123456789")!=std::string::npos)continue;
      old.push_back(e);
    }
    std::sort(old.begin(),old.end(),[](const auto& a,const auto& b){return a.path().filename()>b.path().filename();});
    bool ok=true;
    for(size_t i=8;i<old.size();++i){std::error_code ec;std::filesystem::remove(old[i].path(),ec);if(ec)ok=false;}
    return ok;
  }
  void Run() noexcept {
    try{
      const auto dir=std::filesystem::temp_directory_path()/"RVCRealtime"/"logs";
      const auto stamp=std::chrono::system_clock::now().time_since_epoch().count();
      const std::string prefix="diagnostics_"+std::to_string(stamp)+"_";
      unsigned segment=0;
      size_t bytes=0;
      std::filesystem::path path;
      bool initialized=false;
      uint64_t reportedDrops=0;
      unsigned shutdownRetries=0;
      auto lastPrune=std::chrono::steady_clock::time_point::min();
      for(;;){
        std::deque<std::string> batch;
        bool stop=false;uint64_t lost=0;
        {
          std::unique_lock<std::mutex> lock(mutex_);
          wake_.wait_for(lock,std::chrono::milliseconds(500),[this]{return stopping_;});
          pending_.swap(batch);stop=stopping_;lost=dropped_;
        }
        if(batch.empty()&&stop&&lost==reportedDrops)break;
        if(batch.empty()&&lost==reportedDrops)continue;
        bool ok=true;
        try{
          if(!initialized){
            std::filesystem::create_directories(dir);
            path=dir/(prefix+"0.log");initialized=true;
          }
          const auto now=std::chrono::steady_clock::now();
          if(lastPrune==std::chrono::steady_clock::time_point::min()||now-lastPrune>=std::chrono::seconds(60)){
            try{retentionError_.store(!Prune(dir,prefix));}catch(...){retentionError_.store(true);}
            lastPrune=now;
          }
          if(lost!=reportedDrops){
            batch.push_front("writer_queue_dropped_total="+std::to_string(lost));
          }
          while(!batch.empty()){
            const auto& row=batch.front();
            const std::string entry=row+"\n";
            if(bytes+entry.size()>kBytes){
              const auto next=dir/(prefix+std::to_string((segment+1)%4)+".log");
              std::ofstream reset(next,std::ios::binary|std::ios::trunc);
              if(!reset){ok=false;break;}
              reset.close();if(!reset){ok=false;break;}
              ++segment;bytes=0;path=next;
            }
            // Batch writes: commit queued rows only after successful flush/close.
            std::string chunk;size_t rows=0;
            for(const auto& item:batch){
              if(bytes+chunk.size()+item.size()+1>kBytes)break;
              chunk+=item;chunk+='\n';++rows;
            }
            if(!rows){ok=false;break;}
            std::ofstream file(path,std::ios::binary|std::ios::app);
            if(!file){ok=false;break;}
            file.write(chunk.data(),static_cast<std::streamsize>(chunk.size()));
            file.flush();file.close();
            if(!file){ok=false;break;}
            bytes+=chunk.size();
            for(size_t i=0;i<rows;++i){
              if(batch.front().rfind("writer_queue_dropped_total=",0)==0)reportedDrops=lost;
              batch.pop_front();
            }
          }
        }catch(...){ok=false;}
        diskError_.store(!ok);
        const bool exhausted=!ok&&stop&&shutdownRetries>=3;
        if(!batch.empty()){
          if(batch.front().rfind("writer_queue_dropped_total=",0)==0)batch.pop_front();
          std::lock_guard<std::mutex> lock(mutex_);
          if(exhausted){dropped_+=batch.size();break;}
          while(!batch.empty()){pending_.push_front(std::move(batch.back()));batch.pop_back();}
          while(pending_.size()>kPending){pending_.pop_front();++dropped_;}
        }
        if(exhausted)break;
        if(!ok&&stop){++shutdownRetries;std::this_thread::sleep_for(std::chrono::milliseconds(250));}
      }
    }catch(...){diskError_.store(true);}
  }
public:
  DiagnosticLog(){try{writer_=std::thread([this]{Run();});}catch(...){diskError_.store(true);}}
  ~DiagnosticLog(){{std::lock_guard<std::mutex> lock(mutex_);stopping_=true;}wake_.notify_one();if(writer_.joinable())writer_.join();}
  bool Enabled()const noexcept{return true;}
  void Record(const std::string& message) noexcept {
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
    return std::string("{\"enabled\":true,\"disk_error\":")+(diskError_.load()?"true":"false")+
      ",\"retention_error\":"+(retentionError_.load()?"true":"false")+",\"recent_rows\":"+std::to_string(history_.size())+",\"pending_rows\":"+std::to_string(pending_.size())+",\"dropped_rows\":"+std::to_string(dropped_)+"}";
  }
  // Download a bounded snapshot on the HTTP thread, never on the audio thread.
  // No request path or filename is accepted; configuration JSON is excluded.
  bool Export(std::string& out){
    std::unique_lock<std::mutex> exportLock(exportMutex_,std::try_to_lock);
    if(!exportLock.owns_lock())return false;
    out="RVCRealtime diagnostic export\n"
        "Saved log files plus current in-memory history. Recent rows can also appear in saved files.\n"
        "Snapshot while recording continues; no raw audio is recorded.\n";
    struct Entry { std::filesystem::path path; std::filesystem::file_time_type time; bool worker; };
    std::vector<Entry> files;
    try{
      const auto dir=std::filesystem::temp_directory_path()/"RVCRealtime"/"logs";
      std::error_code ec;
      if(std::filesystem::exists(dir,ec)&&!ec){
        for(const auto& e:std::filesystem::directory_iterator(dir)){
          const auto st=e.symlink_status(ec);
          if(ec||!std::filesystem::is_regular_file(st))continue;
#if defined(_WIN32)
          const DWORD attrs=GetFileAttributesW(e.path().c_str());
          if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))continue;
#endif
          const auto n=e.path().filename().u8string();
          const auto digits=[](const std::string& v){
            return !v.empty()&&v.find_first_not_of("0123456789")==std::string::npos;
          };
          bool diag=false,worker=false;
          if(n.rfind("diagnostics_",0)==0&&n.size()>17&&n.substr(n.size()-4)==".log"){
            const auto token=n.substr(12,n.size()-16);
            const auto split=token.find('_');
            diag=split!=std::string::npos&&split+2==token.size()&&digits(token.substr(0,split))&&token.back()>='0'&&token.back()<='3';
          }
          if(n.rfind("instance_",0)==0){
            for(const std::string suffix:{".json.process.log",".json.log"}){
              if(n.size()<=9+suffix.size()||n.compare(n.size()-suffix.size(),suffix.size(),suffix)!=0)continue;
              const auto token=n.substr(9,n.size()-9-suffix.size());
              const auto a=token.find('_'),b=a==std::string::npos?a:token.find('_',a+1);
              worker=a!=std::string::npos&&b!=std::string::npos&&digits(token.substr(0,a))&&digits(token.substr(a+1,b-a-1))&&digits(token.substr(b+1));
            }
          }
          if(!diag&&!worker)continue;
          auto time=e.last_write_time(ec);
          if(ec)time=std::filesystem::file_time_type::min();
          files.push_back({e.path(),time,worker});
        }
      }else if(ec)out+="[Log directory unavailable]\n";
    }catch(...){out+="[Log directory scan incomplete]\n";}
    std::sort(files.begin(),files.end(),[](const Entry& a,const Entry& b){return a.time==b.time?a.path>b.path:a.time>b.time;});
    size_t diagnosticCount=0,workerCount=0,omitted=0;
    for(const auto& e:files){
      auto& count=e.worker?workerCount:diagnosticCount;
      if(count>=(e.worker?16u:12u)){++omitted;continue;}
      ++count;
      out+="\n===== "+e.path.filename().u8string()+" =====\n";
      try{
        std::ifstream f(e.path,std::ios::binary|std::ios::ate);
        const auto end=f.tellg();
        if(!f||end<std::streampos(0)){out+="[Unable to read file]\n";continue;}
        const auto size=static_cast<std::streamoff>(end);
        const auto limit=static_cast<std::streamoff>(e.worker?1024u*1024u:kBytes);
        const auto bytes=std::min(size,limit);
        if(size>limit)out+="[File tail only; earlier bytes omitted]\n";
        f.seekg(size-bytes,std::ios::beg);
        std::string data(static_cast<size_t>(bytes),'\0');
        f.read(data.data(),static_cast<std::streamsize>(bytes));
        data.resize(static_cast<size_t>(f.gcount()));
        out+=data;
        if(data.size()!=static_cast<size_t>(bytes))out+="\n[File changed or read incomplete]\n";
        out+='\n';
      }catch(...){out+="[Unable to read file]\n";}
    }
    if(omitted)out+="\n[Older files omitted due to export limits: "+std::to_string(omitted)+"]\n";
    out+="\n===== CURRENT DIAGNOSTIC STATE =====\n"+State()+"\n";
    out+="\n===== RECENT IN-MEMORY HISTORY (may overlap saved files) =====\n"+Recent();
    return true;
  }
  std::string Recent(){
    std::lock_guard<std::mutex> lock(mutex_);
    std::string out;
    for(const auto& row:history_)out+=row+"\n";
    return out;
  }
};
class LocalControl {
  DiagnosticLog diagnostics;
  const std::string tanuesaToken;
  httplib::Server server;
  std::thread listener;
  std::mutex mutex;
  ControlCommand pending;
  bool applying=false;
  int selected=0, outputSlot=-1;
  bool switching=false, workerError=false, engineEnabled=true, terminalError=false;
  uint64_t audioCallbackId=0;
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
  static int TanuUrlSlot(const std::string& path){
    static const char* paths[]={"/tanuesa/original.html","/tanuesa/child.html","/tanuesa/girl.html","/tanuesa/male.html","/tanuesa/robot.html"};
    for(int i=0;i<5;++i)if(path==paths[i])return i;
    return -1;
  }
  static bool TanuOrigin(const std::string& origin){
    if(origin=="null"||origin=="http://absolute"||origin=="https://absolute")return true; // file:// and opaque local HTML contexts
    for(const std::string base:{"http://127.0.0.1","http://localhost","http://[::1]"}){
      if(origin==base)return true;
      if(origin.rfind(base+":",0)==0){
        const auto p=origin.substr(base.size()+1);
        if(!p.empty()&&p.size()<=5&&p.find_first_not_of("0123456789")==std::string::npos)return true;
      }
    }
    return false;
  }
public:
  explicit LocalControl(std::string token={}) : tanuesaToken(std::move(token)) {
    server.set_default_headers({{"Cache-Control","no-store"},{"X-Content-Type-Options","nosniff"},{"X-Frame-Options","DENY"}});
    server.set_payload_max_length(65536); // URL-encoded local paths and parameter values
    server.set_pre_routing_handler([this](const httplib::Request& req,httplib::Response& res){
      const std::string host="127.0.0.1:"+std::to_string(port);
      const auto origin=req.get_header_value("Origin");
      const bool tanu=req.method=="GET"&&(TanuUrlSlot(req.path)>=0||(req.path=="/tanuesa/ws"&&TanuOrigin(origin)));
      if(req.get_header_value("Host")!=host||(!tanu&&((!origin.empty()&&origin!="http://"+host)||req.get_header_value("Sec-Fetch-Site")=="cross-site"))){
        res.status=403;res.set_content("forbidden","text/plain");return httplib::Server::HandlerResponse::Handled;
      }
      return httplib::Server::HandlerResponse::Unhandled;
    });
    server.set_logger([this](const httplib::Request& req,const httplib::Response& res){
      if(req.method=="POST")diagnostics.Record("http "+req.method+" "+req.path.substr(0,128)+" status="+std::to_string(res.status));
    });
    server.Get("/diagnostics/state",[this](const auto&,auto& res){res.set_content(diagnostics.State(),"application/json");});
    server.Get("/diagnostics/recent",[this](const auto&,auto& res){res.set_content(diagnostics.Recent(),"text/plain; charset=utf-8");});
    server.Get("/diagnostics/download",[this](const auto&,auto& res){
      std::string data;
      try{
        if(!diagnostics.Export(data)){res.status=429;res.set_content("Another export is running.","text/plain");return;}
        res.set_header("Content-Disposition","attachment; filename=\"RVCRealtime-diagnostics.log\"");
        res.set_content(std::move(data),"text/plain; charset=utf-8");
      }catch(...){res.status=500;res.set_content("Diagnostic export failed.","text/plain");}
    });
    server.Get("/",[](const auto&,auto& res){res.set_redirect("/control.html");});
    server.Get("/control.html",[](const auto&,auto& res){res.set_content(kControlPage,"text/html; charset=utf-8");});
    // Tanuesa's URL operation embeds an iframe. This public page is inert
    // without the unguessable capability in the URL fragment. GET never queues
    // a command. Only these five paths may be embedded, not Control/settings.
    for(const char* name:{"original","child","girl","male","robot"}){
      server.Get("/tanuesa/"+std::string(name)+".html",[](const auto&,auto& res){
        res.headers.erase("X-Frame-Options");
        res.set_header("Referrer-Policy","no-referrer");
        res.set_header("Content-Security-Policy","default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src ws://127.0.0.1:18765; base-uri 'none'; form-action 'none'");
        res.set_content(R"TANUURL(<!doctype html><html lang="ja"><head><meta charset="utf-8"><title>RVC たぬえさ3 URL operation</title><script>
window.onload=function(){
  const slot=["original.html","child.html","girl.html","male.html","robot.html"].indexOf(location.pathname.split("/").pop());
  const token=new URLSearchParams(location.hash.slice(1)).get("token");
  const fail=()=>{document.documentElement.dataset.result="error";document.body.textContent="RVC切替失敗：ControlのURL・接続状態を確認";};
  if(slot<0||!token||!(/^[0-9a-f]{64}$/).test(token)){fail();return;}
  let finished=false,attempt=0;
  function connect(){
    if(finished)return;
    attempt++;
    let ws;
    try{ws=new WebSocket("ws://127.0.0.1:18765/tanuesa/ws");}catch(e){finished=true;fail();return;}
    let received=false;
    const timer=setTimeout(()=>{if(!received){finished=true;ws.close();fail();}},2500);
    ws.onopen=()=>ws.send(String(slot)+":"+token);
    ws.onmessage=e=>{
      if(received)return;
      received=true;clearTimeout(timer);ws.close();
      if(e.data==="202"){finished=true;document.documentElement.dataset.result="accepted";}
      else if(e.data==="409"&&attempt<10){setTimeout(connect,100);}
      else{finished=true;fail();}
    };
    ws.onerror=ws.onclose=()=>{if(!received&&!finished){finished=true;clearTimeout(timer);fail();}};
  }
  connect();
};
</script></head><body style="margin:0;background:transparent"></body></html>)TANUURL","text/html; charset=utf-8");
      });
    }
    // Native Tanuesa HTML operation protocol; command capability stays in the
    // WebSocket message, never in the handshake URL or diagnostic logs.
    server.WebSocket("/tanuesa/ws",[this](const httplib::Request& req,httplib::ws::WebSocket& ws){
      const auto host=req.get_header_value("Host");
      const auto origin=req.get_header_value("Origin");
      if((host!="127.0.0.1:"+std::to_string(port)&&host!="localhost:"+std::to_string(port))||!TanuOrigin(origin)){
        diagnostics.Record("tanuesa_ws rejected origin_or_host");ws.close(httplib::ws::CloseStatus::PolicyViolation);return;
      }
      ws.set_read_timeout(2);
      std::string msg;
      if(ws.read(msg)!=httplib::ws::Text){diagnostics.Record("tanuesa_ws no_command");return;}
      // Exactly one slot, separator, and 64-hex per-user capability.
      if(msg.size()!=66||msg[1]!=':'||msg[0]<'0'||msg[0]>'4'||tanuesaToken.size()!=64||msg.substr(2)!=tanuesaToken){
        diagnostics.Record("tanuesa_ws rejected command");ws.send("403");ws.close();return;
      }
      ControlCommand cmd;cmd.kind=ControlCommand::Select;cmd.slot=msg[0]-'0';
      httplib::Response res;Queue(cmd,res);
      diagnostics.Record("tanuesa_ws slot="+std::to_string(cmd.slot)+" status="+std::to_string(res.status));
      ws.send(std::to_string(res.status));ws.close();
    });
    server.Get("/status",[this](const auto&,auto& res){
      std::lock_guard<std::mutex> lock(mutex);
      std::string json="{\"selected\":"+std::to_string(selected)+",\"echo\":"+(echo?"true":"false")+",\"keys\":[";
      for(unsigned i=0;i<keys.size();++i){if(i)json+=",";json+=std::to_string(keys[i]);}
      json+="],\"pending\":";json+=(pending.kind!=ControlCommand::None||applying)?"true":"false";
      json+=",\"output_slot\":"+std::to_string(outputSlot)+",\"switching\":"+(switching?"true":"false");
      json+=",\"worker_error\":";json+=(workerError?"true":"false");
      json+=",\"audio_callback_id\":\""+std::to_string(audioCallbackId)+"\"";
      json+=",\"engine_enabled\":";json+=(engineEnabled?"true":"false");
      json+=",\"terminal_error\":";json+=(terminalError?"true":"false");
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
               bool keyActive=false,uint32_t keyError=0,std::string audioAudit={},bool engine=true,bool terminal=false,uint64_t callbacks=0){
    std::lock_guard<std::mutex> lock(mutex);
    selected=slot;echo=held;keys=mapping;outputSlot=audible;switching=transitioning;workerError=failed;
    hotkeyActive=keyActive;hotkeyError=keyError;auditAudio=std::move(audioAudit);engineEnabled=engine;terminalError=terminal;audioCallbackId=callbacks;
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
