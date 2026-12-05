#include "http/LocalControl.hpp"
#include <iostream>
#include <cstdlib>
int main(){
  // Force a recoverable filesystem error and verify the queued row is saved
  // after recovery. Use only a private test temp folder.
#ifdef _WIN32
  {
    const auto original=std::filesystem::temp_directory_path();
    const auto sandbox=original/("rvc_log_regression_"+std::to_string(GetTickCount64()));
    std::filesystem::create_directories(sandbox);
    const std::wstring savedTemp=_wgetenv(L"TEMP")?_wgetenv(L"TEMP"):L"";
    const std::wstring savedTmp=_wgetenv(L"TMP")?_wgetenv(L"TMP"):L"";
    _wputenv_s(L"TEMP",sandbox.c_str());_wputenv_s(L"TMP",sandbox.c_str());
    std::ofstream(sandbox/"RVCRealtime")<<"blocked directory";
    {
      voicebank::DiagnosticLog log;
      for(int i=0;i<2100;++i)log.Record("overflow_test "+std::to_string(i));
      log.Record("RETRY_SENTINEL");
      std::this_thread::sleep_for(std::chrono::milliseconds(1100));
      if(log.State().find("\"disk_error\":true")==std::string::npos)return 50;
      std::filesystem::remove(sandbox/"RVCRealtime");
      const auto dir=sandbox/"RVCRealtime"/"logs";
      std::filesystem::create_directories(dir);
      for(int i=0;i<10;++i)std::ofstream(dir/("diagnostics_100"+std::to_string(i)+"_0.log"))<<"old";
      std::ofstream(dir/"worker_do_not_delete.log")<<"keep";
      std::this_thread::sleep_for(std::chrono::milliseconds(1600));
      if(log.State().find("\"disk_error\":false")==std::string::npos)return 51;
    }
    unsigned count=0;bool found=false,lossRecorded=false;
    const auto dir=sandbox/"RVCRealtime"/"logs";
    for(const auto& e:std::filesystem::directory_iterator(dir)){
      if(e.path().filename().string().rfind("diagnostics_",0)!=0)continue;
      ++count;std::ifstream f(e.path());std::string data((std::istreambuf_iterator<char>(f)),{});
      if(data.find("RETRY_SENTINEL")!=std::string::npos)found=true;
      if(data.find("writer_queue_dropped_total=")!=std::string::npos)lossRecorded=true;
    }
    if(!found||!lossRecorded||count!=9||!std::filesystem::exists(dir/"worker_do_not_delete.log"))return 52;
    _wputenv_s(L"TEMP",savedTemp.c_str());_wputenv_s(L"TMP",savedTmp.c_str());
    std::filesystem::remove_all(sandbox);
    std::cout<<"LOG_RETRY_AND_RETENTION_PASS\n";
  }
#endif
  const int port=voicebank::kControlPort;
  // Bind, reject a competing instance, then release and bind the same port.
  {
    voicebank::LocalControl first;
    if(first.Port()!=port)return 13;
    voicebank::LocalControl conflict;
    if(conflict.Port()>0||conflict.URL().find("bind failed")==std::string::npos)return 14;
  }
  {
    const std::string localToken(64,'a');
    voicebank::LocalControl control(localToken);
    if(control.Port()!=port || control.URL()!="http://127.0.0.1:18765/control.html")return 1;
    httplib::Client client("127.0.0.1",port);
    auto page=client.Get("/control.html");if(!page||page->status!=200||page->body.find("VoiceBank Control")==std::string::npos)return 2;
    const char* pages[]={"/original.html","/child.html","/girl.html","/male.html","/robot.html"};
    for(int slot=0;slot<5;++slot){
      if(page->body.find(std::string("http://127.0.0.1:18765")+pages[slot])==std::string::npos)return 32;
      auto voice=client.Get(pages[slot]);
      if(!voice||voice->status!=200||voice->body.find("const slot="+std::to_string(slot)+";")==std::string::npos||
        voice->body.find("fetch('/select',{method:'POST'")==std::string::npos||voice->body.find("s.terminal_error")==std::string::npos||voice->body.find("s.engine_enabled")==std::string::npos||voice->body.find("i<240")!=std::string::npos)return 29;
      if(control.Take().kind!=voicebank::ControlCommand::None)return 30;
      auto cross=client.Get(pages[slot],httplib::Headers{{"Sec-Fetch-Site","cross-site"}});
      if(!cross||cross->status!=403)return 31;
    }
    auto ds=client.Get("/diagnostics/state");
    if(!ds||ds->status!=200||ds->body.find("\"enabled\":true")==std::string::npos)return 33;
    control.RecordDiagnostic("auto_diagnostic_test missing_wet_frames=64");
    auto recent=client.Get("/diagnostics/recent");
    if(!recent||recent->status!=200||recent->body.find("auto_diagnostic_test missing_wet_frames=64")==std::string::npos)return 34;
    auto off=client.Post("/diagnostics/enable","enabled=0","application/x-www-form-urlencoded");
    if(!off||off->status!=404||!control.DiagnosticsEnabled())return 35;
    if(page->body.find("/diagnostics/recent")==std::string::npos||page->body.find("/diagnostics/download")==std::string::npos)return 39;
    auto download=client.Get("/diagnostics/download");
    if(!download||download->status!=200||download->get_header_value("Content-Disposition")!="attachment; filename=\"RVCRealtime-diagnostics.log\""||download->body.find("auto_diagnostic_test missing_wet_frames=64")==std::string::npos)return 53;
    auto denied=client.Get("/diagnostics/download",httplib::Headers{{"Origin","https://example.invalid"}});
    if(!denied||denied->status!=403)return 54;
    auto tanuDenied=client.Post("/tanuesa/select",httplib::Headers{{"Origin","null"}},"slot=2&token=wrong","application/x-www-form-urlencoded");
    if(!tanuDenied||tanuDenied->status!=403)return 55;
    auto remoteDenied=client.Post("/tanuesa/select",httplib::Headers{{"Origin","https://example.invalid"}},"slot=2&token="+localToken,"application/x-www-form-urlencoded");
    if(!remoteDenied||remoteDenied->status!=403)return 56;
    auto tanuGet=client.Get("/tanuesa/select?slot=2&token="+localToken);
    if(!tanuGet||tanuGet->status!=404)return 57;
    auto tanuSettings=client.Get("/settings",httplib::Headers{{"Origin","null"}});
    if(!tanuSettings||tanuSettings->status!=403)return 58;
    if(control.Take().kind!=voicebank::ControlCommand::None)return 59;
    auto bad=client.Post("/select", "slot=5","application/x-www-form-urlencoded");if(!bad||bad->status!=400)return 3;
    auto forbidden=client.Post("/select",httplib::Headers{{"Origin","https://example.com"}},"slot=2","application/x-www-form-urlencoded");if(!forbidden||forbidden->status!=403)return 4;
    auto duplicate=client.Post("/select","slot=2&slot=3","application/x-www-form-urlencoded");
    if(!duplicate||duplicate->status!=400)return 25;
    duplicate=client.Post("/keys","k0=7&k0=8&k1=8&k2=9&k3=10&k4=11&k5=12","application/x-www-form-urlencoded");
    if(!duplicate||duplicate->status!=400)return 26;
    duplicate=client.Post("/settings",httplib::Headers{{"Origin","http://127.0.0.1:18765"}},"root=C%3A%5CRVC&root=C%3A%5Cother","application/x-www-form-urlencoded");
    if(!duplicate||duplicate->status!=400)return 27;
    if(control.Take().kind!=voicebank::ControlCommand::None)return 28;
    auto accepted=client.Post("/select","slot=2","application/x-www-form-urlencoded");if(!accepted||accepted->status!=202)return 5;
    if(accepted->get_header_value("X-Control-Command-Id")!="1")return 20;
    auto busy=client.Post("/select","slot=3","application/x-www-form-urlencoded");
    if(!busy||busy->status!=409)return 21;
    auto cmd=control.Take();if(cmd.kind!=voicebank::ControlCommand::Select||cmd.slot!=2)return 6;
    if(control.Take().kind!=voicebank::ControlCommand::None)return 22;
    busy=client.Post("/select","slot=3","application/x-www-form-urlencoded");
    if(!busy||busy->status!=409)return 23;
    control.Publish(cmd.slot,false,voicebank::kDefaultHotkeys,"selected",0,true,false);
    auto status=client.Get("/status");if(!status||status->body.find("\"selected\":2")==std::string::npos||
      status->body.find("\"output_slot\":0")==std::string::npos||status->body.find("\"switching\":true")==std::string::npos)return 7;
    if(status->body.find("\"completed_id\":\"1\"")==std::string::npos||
       status->body.find("\"completed_result\":\"selected\"")==std::string::npos)return 24;
    control.PublishSettings({{"root","C:\\日本語 & RVC"},{"p6","130"}});
    auto settings=client.Get("/settings");
    if(!settings||settings->status!=200||settings->body.find("p6=130")==std::string::npos||settings->body.find("%26")==std::string::npos)return 15;
    auto rejected=client.Post("/settings","root=C%3A%5CRVC","application/x-www-form-urlencoded");
    if(!rejected||rejected->status!=403)return 16;
    auto queued=client.Post("/settings",httplib::Headers{{"Origin","http://127.0.0.1:18765"}},"root=C%3A%5CRVC&p6=130","application/x-www-form-urlencoded");
    if(!queued||queued->status!=202||queued->body!="1"||queued->get_header_value("X-Control-Command-Id")!="2")return 17;
    cmd=control.Take();
    if(cmd.kind!=voicebank::ControlCommand::SaveSettings||cmd.settings.find("root")==cmd.settings.end()||cmd.settings.find("root")->second!="C:\\RVC")return 18;
    control.Publish(2,false,voicebank::kDefaultHotkeys,"settings_saved",0,true,false);
    settings=client.Get("/settings");
    if(!settings||settings->body.find("save_id=1")==std::string::npos||settings->body.find("save_state=settings_saved")==std::string::npos)return 19;
    auto invalid=client.Post("/keys","k0=1&k1=1&k2=3&k3=4&k4=5&k5=6","application/x-www-form-urlencoded");if(!invalid||invalid->status!=400)return 8;
    auto saved=client.Post("/keys","k0=1&k1=2&k2=3&k3=4&k4=5&k5=6","application/x-www-form-urlencoded");if(!saved||saved->status!=202||saved->get_header_value("X-Control-Command-Id")!="3")return 9;
    cmd=control.Take();if(cmd.kind!=voicebank::ControlCommand::SaveKeys||cmd.keys!=voicebank::HotkeyMapping{1,2,3,4,5,6})return 10;
    control.Publish(2,true,cmd.keys,"saved",2,false,false,true,0);
    status=client.Get("/status");if(!status||status->body.find("\"echo\":true")==std::string::npos||status->body.find("\"keys\":[1,2,3,4,5,6]")==std::string::npos||
      status->body.find("\"hotkey_active\":true")==std::string::npos||status->body.find("\"hotkey_error\":0")==std::string::npos||
      status->body.find("\"output_slot\":2")==std::string::npos||status->body.find("\"switching\":false")==std::string::npos)return 11;
  }
  bool saved=false;
  const auto dir=std::filesystem::temp_directory_path()/"RVCRealtime"/"logs";
  for(const auto& entry:std::filesystem::directory_iterator(dir)){
    if(entry.path().filename().string().find("diagnostics_")!=0)continue;
    std::ifstream f(entry.path(),std::ios::binary);
    const std::string data((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());
    if(data.find("auto_diagnostic_test missing_wet_frames=64")!=std::string::npos){saved=true;break;}
  }
  if(!saved)return 40;
  httplib::Client stopped("127.0.0.1",port);stopped.set_connection_timeout(1,0);
  if(stopped.Get("/status"))return 12;
  std::cout<<"Fixed HTTP port, collision rejection, rebind, page, validation, command handoff, status, shutdown passed\n";
}
