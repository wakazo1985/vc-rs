// Prevent Windows.h from including legacy Winsock 1.1 before cpp-httplib.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "WorkerClient.hpp"
#include "ControlPanel.hpp"
#include "ShortcutController.hpp"
#include "HeldEcho.hpp"
#include <cstdlib>
#include <iostream>
#include <vector>
#include <chrono>
#include <thread>
int main() {
 auto check=[](bool ok){if(!ok){std::cerr<<"Integration check failed\n";std::exit(1);}};
 rvc::WorkerClient worker;
 using Profile=voicebank::ControlPanel::Profile;
 auto file=std::filesystem::temp_directory_path()/L"voicebank-stage13-fixture.txt";
 std::filesystem::remove(file);
 voicebank::ControlPanel panel;
 check(worker.selectCharacter(0));
 check(panel.start(file,[&](unsigned slot,const std::optional<Profile>& p){
   if(!slot)return worker.selectCharacter(0);
   return p&&worker.selectCharacter(slot,p->model,p->index,rvc::WorkerClient::CharacterProfile{p->pitch,p->indexRate,p->rmsMix,p->f0});
 },[](const auto&){return true;},[&]{return voicebank::ControlPanel::Status{worker.characterSlot(),worker.characterReady(),false,false,"{}",worker.statusText()};}));
 httplib::Client client(panel.url());
 auto state=client.Get("/api/state");check(state&&state->status==200);
 auto at=state->body.find("\"token\":\"");check(at!=std::string::npos);
 httplib::Headers headers{{"X-VoiceBank-Control",state->body.substr(at+9,32)}};
 std::string body;
 for(int i=0;i<6;++i){if(i)body+="&";body+="k"+std::to_string(i)+"="+std::to_string(118+i);}
 for(int i=0;i<4;++i)for(int k=0;k<6;++k){
   body+="&p"+std::to_string(i)+"_"+std::to_string(k)+"=";
   const char* fields[]={"fixture.pth","fixture.index","12","0","0.5","0"};
   body+=k==0?"fixture"+std::to_string(i)+".pth":std::string(fields[k]);
 }
 auto saved=client.Post("/api/config",headers,body,"application/x-www-form-urlencoded");check(saved&&saved->status==200);
 auto selected=client.Post("/api/select",headers,"slot=1","application/x-www-form-urlencoded");check(selected&&selected->status==200);
 const auto generation=worker.requestedVersion();
 voicebank::KeyEdges edges({VK_F7,VK_F8,VK_F9,VK_F10,VK_F11,VK_F12});
 auto slot=edges.event(VK_F8,true);check(slot==1&&panel.choose(slot)&&worker.requestedVersion()==generation);
 check(edges.event(VK_F8,true)==-1);
 auto end=std::chrono::steady_clock::now()+std::chrono::seconds(10);
 while(worker.status()!=rvc::kStatusError&&std::chrono::steady_clock::now()<end)std::this_thread::sleep_for(std::chrono::milliseconds(20));
 check(worker.status()==rvc::kStatusError&&!worker.characterReady()&&worker.characterSlot()==1);
 state=client.Get("/api/state");check(state&&state->body.find("Select a model and RVC runtime")!=std::string::npos);
 check(panel.choose(1)&&worker.requestedVersion()==generation);
 check(panel.choose(2)&&worker.characterSlot()==2&&worker.requestedVersion()!=generation);
 check(panel.choose(0)&&worker.characterSlot()==0);
 panel.stop();check(panel.url().empty());std::filesystem::remove(file);
 voicebank::HeldEcho echo;echo.prepare(48000);
 std::vector<float> l(32768),r(32768);float* out[]{l.data(),r.data()};
 l[0]=r[0]=0.5f;echo.process(out,2,1,true,0);
 std::fill(l.begin(),l.end(),0);std::fill(r.begin(),r.end(),0);
 // Released and re-pressed before next callback: serial change must discard previous tail.
 echo.process(out,2,static_cast<int>(l.size()),true,1);
 for(size_t i=0;i<l.size();++i)check(l[i]==0&&r[i]==0);
 std::cout<<"Integrated HTTP/key request, error state, duplicate selection and echo reset passed. No model/GPU/host test.\n";
}
