#include "ControlPanel.hpp"
#include <cstdlib>
#include <iostream>
int main(){
 auto check=[](bool b){if(!b){std::cerr<<"HTTP test failed\n";std::exit(1);}};
 auto file=std::filesystem::temp_directory_path()/L"voicebank-stage10-test.txt";
 std::filesystem::remove(file);
 std::atomic<int> selected{-1};
 voicebank::ControlPanel panel;
 auto select=[&](unsigned s,const std::optional<voicebank::ControlPanel::Profile>&){selected=static_cast<int>(s);return true;};
 auto bind=[](const voicebank::ControlPanel::Keys&){return true;};
 auto state=[&]{return voicebank::ControlPanel::Status{selected.load(),false,false,false};};
 check(panel.start(file,select,bind,state));
 httplib::Client c(panel.url());
 auto h=c.Get("/control.html");check(h&&h->status==200&&h->body.find("VoiceBank")!=std::string::npos);
 auto s=c.Get("/api/state");check(s&&s->status==200);
 auto at=s->body.find("\"token\":\"");check(at!=std::string::npos);
 auto token=s->body.substr(at+9,32);
 httplib::Headers headers{{"X-VoiceBank-Control",token}};
 auto bad=c.Post("/api/select","slot=0","application/x-www-form-urlencoded");check(bad&&bad->status==403);
 auto good=c.Post("/api/select",headers,"slot=0","application/x-www-form-urlencoded");check(good&&good->status==200&&selected==0);
 auto missing=c.Post("/api/select",headers,"slot=1","application/x-www-form-urlencoded");check(missing&&missing->status==409);
 std::string body;
 for(int i=0;i<6;++i){if(i)body+="&";body+="k"+std::to_string(i)+"="+std::to_string(118+i);}
 for(int i=0;i<4;++i)for(int k=0;k<6;++k){body+="&p"+std::to_string(i)+"_"+std::to_string(k)+"=";if(i==0){const char* v[]={"fixture.pth","fixture.index","12","0","0.5","0"};body+=v[k];}}
 auto save=c.Post("/api/config",headers,body,"application/x-www-form-urlencoded");check(save&&save->status==200&&std::filesystem::exists(file));
 auto chosen=c.Post("/api/select",headers,"slot=1","application/x-www-form-urlencoded");check(chosen&&chosen->status==200&&selected==1);
 panel.stop();check(panel.url().empty());
 check(panel.start(file,select,bind,state));check(panel.choose(1)&&selected==1);
 panel.stop();std::filesystem::remove(file);
 std::cout<<"HTTP local routes, auth, explicit profile and persistence passed; host not tested.\n";
}
