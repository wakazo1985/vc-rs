#include "http/LocalControl.hpp"
#include <iostream>
#include <cstdlib>
int main(){
  const int port=voicebank::kControlPort;
  // Bind, reject a competing instance, then release and bind the same port.
  {
    voicebank::LocalControl first;
    if(first.Port()!=port)return 13;
    voicebank::LocalControl conflict;
    if(conflict.Port()>0||conflict.URL().find("bind failed")==std::string::npos)return 14;
  }
  {
    voicebank::DiagnosticCapture capture;
    voicebank::LocalControl control(&capture);
    if(control.Port()!=port || control.URL()!="http://127.0.0.1:18765/control.html")return 1;
    httplib::Client client("127.0.0.1",port);
    auto page=client.Get("/control.html");if(!page||page->status!=200||page->body.find("VoiceBank Control")==std::string::npos)return 2;
    const char* pages[]={"/original.html","/child.html","/girl.html","/male.html","/robot.html"};
    for(int slot=0;slot<5;++slot){
      if(page->body.find(std::string("http://127.0.0.1:18765")+pages[slot])==std::string::npos)return 32;
      auto voice=client.Get(pages[slot]);
      if(!voice||voice->status!=200||voice->body.find("const slot="+std::to_string(slot)+";")==std::string::npos||
        voice->body.find("fetch('/select',{method:'POST'")==std::string::npos)return 29;
      if(control.Take().kind!=voicebank::ControlCommand::None)return 30;
      auto cross=client.Get(pages[slot],httplib::Headers{{"Sec-Fetch-Site","cross-site"}});
      if(!cross||cross->status!=403)return 31;
    }
    auto ds=client.Get("/diagnostics/state");
    if(!ds||ds->status!=200||ds->body.find("\"enabled\":true")==std::string::npos)return 33;
    control.RecordDiagnostic("test audio missing_wet_frames=64");
    if(control.DiagnosticText().find("missing_wet_frames=64")==std::string::npos)return 34;
    auto deny=client.Post("/diagnostics/enable","enabled=0","application/x-www-form-urlencoded");
    if(!deny||deny->status!=403)return 35;
    const httplib::Headers origin{{"Origin","http://127.0.0.1:18765"}};
    auto off=client.Post("/diagnostics/enable",origin,"enabled=0","application/x-www-form-urlencoded");
    if(!off||off->status!=200||control.DiagnosticsEnabled())return 36;
    control.RecordDiagnostic("test disabled sentinel");
    if(control.DiagnosticText().find("test disabled sentinel")!=std::string::npos)return 37;
    auto on=client.Post("/diagnostics/enable",origin,"enabled=1","application/x-www-form-urlencoded");
    if(!on||on->status!=200||!control.DiagnosticsEnabled())return 38;
    if(page->body.find("/diagnostics/download")==std::string::npos||page->body.find("/diagnostics/enable")==std::string::npos)return 39;
    auto empty=client.Get("/diagnostics/download");if(!empty||empty->status==200)return 40;
    auto forbiddenCapture=client.Post("/diagnostics/start","","text/plain");if(!forbiddenCapture||forbiddenCapture->status!=403)return 41;
    const char* python=std::getenv("RVC_TEST_PYTHON");
    if(python&&*python)control.PublishSettings({{"python",python},{"p6","130"}});
    capture.SetRate(48000);
    auto started=client.Post("/diagnostics/start",origin,"","text/plain");if(!started||started->status!=200||!capture.Active())return 42;
    float in[]={0.25f,-0.5f,0.75f,0.f},out[]={0.125f,-0.25f,0.375f,0.f};float* inputs[]={in};float* outputs[]={out};
    auto lock=capture.Begin(inputs,1,4);if(!lock.owns_lock())return 43;capture.Finish(lock,outputs,1,4);
    auto busyExport=client.Get("/diagnostics/download");if(!busyExport||busyExport->status!=409)return 44;
    auto stoppedCapture=client.Post("/diagnostics/stop",origin,"","text/plain");
    if(!stoppedCapture||stoppedCapture->status!=200||capture.Active()||stoppedCapture->body.find("\"frames\":4")==std::string::npos)return 45;
    if(python&&*python){
      client.set_read_timeout(90,0);
      auto bundle=client.Get("/diagnostics/download");
      if(!bundle||bundle->status!=200||bundle->body.substr(0,2)!="PK"){if(bundle)std::cerr<<bundle->body;return 46;}
      if(!voicebank::WriteDiagnosticText("diagnostic-test.zip",bundle->body))return 47;
    }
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
  httplib::Client stopped("127.0.0.1",port);stopped.set_connection_timeout(1,0);
  if(stopped.Get("/status"))return 12;
  std::cout<<"Fixed HTTP port, collision rejection, rebind, page, validation, command handoff, status, shutdown passed\n";
}
