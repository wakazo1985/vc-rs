#pragma once
#include "httplib.h"
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>
#include <optional>
#include "ControlHtml.hpp"

namespace voicebank {
class ControlPanel {
public:
    using Keys=std::array<unsigned,6>;
    struct Profile { std::string model,index; float pitch,indexRate,rmsMix; unsigned f0; };
    struct Status { int selected; bool ready,keys,error; };
    using Select=std::function<bool(unsigned,const std::optional<Profile>&)>;
    using Bind=std::function<bool(const Keys&)>;
    using State=std::function<Status()>;
    ~ControlPanel(){stop();}
    std::string url() const { const int p=port_.load(); return p>0?"http://127.0.0.1:"+std::to_string(p):""; }
    bool choose(unsigned slot) {
        if(slot==0) return select_ && select_(0,std::nullopt);
        if(slot>4) return false;
        Config c; { std::lock_guard<std::mutex> lock(stateMutex_); c=config_; }
        auto p=profile(c,slot-1);
        return p && select_ && select_(slot,p);
    }
    bool start(std::filesystem::path file,Select select,Bind bind,State state) {
        if(port_.load()>0)return true;
        stop();
        file_=std::move(file);select_=std::move(select);bind_=std::move(bind);state_=std::move(state);
        unsigned char random[16]{};
        if(BCryptGenRandom(nullptr,random,sizeof(random),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0)return false;
        std::ostringstream token;for(auto x:random)token<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(x);
        token_=token.str();
        Config c;
        if(std::filesystem::exists(file_) && !load(c))return false;
        {std::lock_guard<std::mutex> lock(stateMutex_);config_=c;}
        server_=std::make_unique<httplib::Server>();
        server_->set_pre_routing_handler([this](const auto& req,auto& res) {
            res.set_header("Cache-Control","no-store");
            res.set_header("X-Content-Type-Options","nosniff");
            res.set_header("X-Frame-Options","DENY");
            res.set_header("Referrer-Policy","no-referrer");
            const auto expected="127.0.0.1:"+std::to_string(port_.load());
            if(req.get_header_value("Host")!=expected ||
               (req.has_header("Origin") && req.get_header_value("Origin")!="http://"+expected) ||
               (req.method=="POST" && req.get_header_value("X-VoiceBank-Control")!=token_)) {
                res.status=403;res.set_content("Forbidden","text/plain");return httplib::Server::HandlerResponse::Handled;
            }
            return httplib::Server::HandlerResponse::Unhandled;
        });
        server_->Get("/",[](const auto&,auto& res){res.set_redirect("/control.html");});
        server_->Get("/control.html",[](const auto&,auto& res){res.set_content(kControlHtml,"text/html; charset=utf-8");});
        server_->Get("/api/state",[this](const auto&,auto& res){
            Config c;{std::lock_guard<std::mutex> lock(stateMutex_);c=config_;}
            const auto s=state_();
            std::string j="{\"token\":"+quote(token_)+",\"selected\":"+std::to_string(s.selected)+",\"ready\":"+(s.ready?"true":"false")+",\"keys\":"+(s.keys?"true":"false")+",\"error\":"+(s.error?"true":"false")+",\"values\":{";
            for(size_t i=0;i<c.size();++i){if(i)j+=",";j+=quote(name(i))+":"+quote(c[i]);}
            res.set_content(j+"}}","application/json");
        });
        server_->Post("/api/select",[this](const auto& req,auto& res){
            unsigned slot=0;
            if(!uintValue(req.get_param_value("slot"),slot)||slot>4){reply(res,400,"Invalid slot");return;}
            reply(res,choose(slot)?200:409, "Selection requested; check worker state", "Profile missing or selection rejected");
        });
        server_->Post("/api/config",[this](const auto& req,auto& res){
            std::lock_guard<std::mutex> lock(writeMutex_);
            Config c;for(size_t i=0;i<c.size();++i){if(!req.has_param(name(i))){reply(res,400,"Missing configuration field");return;}c[i]=req.get_param_value(name(i));}
            Keys keys{};if(!parseKeys(c,keys)){reply(res,400,"Invalid or duplicate key");return;}
            for(unsigned i=0;i<4;++i)if(!validProfileFields(c,i)){reply(res,400,"Invalid profile field");return;}
            if(!save(c)){reply(res,500,"Save failed");return;}
            {std::lock_guard<std::mutex> stateLock(stateMutex_);config_=c;}
            if(!bind_(keys)){reply(res,409,"Saved, but key registration failed or incomplete");return;}
            reply(res,200,"Saved");
        });
        const int p=server_->bind_to_any_port("127.0.0.1");
        if(p<=0){server_.reset();return false;}
        port_.store(p);
        try{thread_=std::thread([this]{server_->listen_after_bind();port_.store(0);});}
        catch(...){server_->stop();server_.reset();port_.store(0);return false;}
        server_->wait_until_ready();
        if(!server_->is_running()){stop();return false;}
        Keys keys{};
        if(parseKeys(c,keys))bind_(keys);
        return true;
    }
    void stop(){
        if(server_)server_->stop();
        if(thread_.joinable())thread_.join();
        server_.reset();port_.store(0);
    }
private:
    using Config=std::array<std::string,30>;
    static std::string name(size_t i){return i<6?"k"+std::to_string(i):"p"+std::to_string((i-6)/6)+"_"+std::to_string((i-6)%6);}
    static bool uintValue(const std::string& s,unsigned& out){
        if(s.empty()||s.find_first_not_of("0123456789")!=std::string::npos)return false;
        try{auto v=std::stoul(s);if(v>255)return false;out=static_cast<unsigned>(v);return true;}catch(...){return false;}
    }
    static bool number(const std::string& s,float& out,float lo,float hi){
        try{size_t n=0;out=std::stof(s,&n);return n==s.size()&&std::isfinite(out)&&out>=lo&&out<=hi;}catch(...){return false;}
    }
    static bool parseKeys(const Config& c,Keys& keys){
        for(size_t i=0;i<6;++i){if(c[i].empty())continue;if(!uintValue(c[i],keys[i])||keys[i]==0||keys[i]>=255)return false;for(size_t j=0;j<i;++j)if(keys[i]==keys[j])return false;}return true;
    }
    static bool validProfileFields(const Config& c,unsigned slot){
        const auto i=6+slot*6;float x;unsigned f;
        for(auto k:{i,i+1})if(c[k].find('\0')!=std::string::npos||c[k].find_first_of("\r\n")!=std::string::npos)return false;
        return (c[i+2].empty()||(number(c[i+2],x,-24,24)&&std::floor(x)==x)) &&
            (c[i+3].empty()||number(c[i+3],x,0,1)) &&
            (c[i+4].empty()||number(c[i+4],x,0,1)) &&
            (c[i+5].empty()||(uintValue(c[i+5],f)&&f<=2));
    }
    static std::optional<Profile> profile(const Config& c,unsigned slot){
        const auto i=6+slot*6;Profile p{};p.model=c[i];p.index=c[i+1];
        if(!validProfileFields(c,slot)||p.model.empty()||
           !number(c[i+2],p.pitch,-24,24)||!number(c[i+3],p.indexRate,0,1)||
           !number(c[i+4],p.rmsMix,0,1)||!uintValue(c[i+5],p.f0)||(p.indexRate!=0&&p.index.empty()))return std::nullopt;
        return p;
    }
    bool load(Config& c){std::ifstream f(file_,std::ios::binary);for(auto& v:c)if(!(f>>std::quoted(v)))return false;Keys keys{};if(!parseKeys(c,keys))return false;for(unsigned i=0;i<4;++i)if(!validProfileFields(c,i))return false;return true;}
    bool save(const Config& c){
        auto tmp=file_;tmp+=L".tmp";
        {std::ofstream f(tmp,std::ios::binary|std::ios::trunc);for(const auto& v:c)f<<std::quoted(v)<<'\n';f.close();if(!f)return false;}
        return MoveFileExW(tmp.c_str(),file_.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
    }
    static std::string quote(const std::string& v){
        std::ostringstream s;s<<'"';for(unsigned char c:v){if(c=='"'||c=='\\')s<<'\\'<<c;else if(c<32)s<<"\\u00"<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(c);else s<<c;}s<<'"';return s.str();
    }
    static void reply(httplib::Response& res,int status,const char* ok,const char* error=nullptr){res.status=status;res.set_content(status>=400&&error?error:ok,"text/plain; charset=utf-8");}
    std::unique_ptr<httplib::Server> server_;std::thread thread_;std::atomic<int> port_{0};
    std::mutex stateMutex_,writeMutex_;Config config_{};std::filesystem::path file_;std::string token_;
    Select select_;Bind bind_;State state_;
};
}
