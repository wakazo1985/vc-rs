#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "ControlServer.hpp"
#include "ControlHtml.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <fstream>
#include <sstream>
#include <utility>
namespace voicebank {
namespace {
bool valid(const KeyMap& k) {
    for(unsigned i=0;i<k.size();++i){
        if(k[i]<1||k[i]>254)return false;
        for(unsigned j=0;j<i;++j)if(k[i]==k[j])return false;
    }return true;
}
bool parseInt(const std::string& s,int& n){
    if(s.empty())return false;
    const auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    return r.ec==std::errc{}&&r.ptr==s.data()+s.size();
}
bool parseKeys(const std::string& s,KeyMap& keys){
    std::istringstream in(s);std::string part;
    for(auto& k:keys){if(!std::getline(in,part,',')||!parseInt(part,k))return false;}
    return in.eof()&&valid(keys);
}
std::string csv(const KeyMap& k){std::ostringstream o;for(unsigned i=0;i<k.size();++i){if(i)o<<',';o<<k[i];}return o.str();}
std::string response(int code,const char* reason,const char* type,const std::string& body){
    return "HTTP/1.1 "+std::to_string(code)+" "+reason+"\r\nContent-Type: "+type+"\r\nContent-Length: "+std::to_string(body.size())+"\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nContent-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'\r\n\r\n"+body;
}
std::filesystem::path defaultSettings(){
    wchar_t path[32768];DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",path,32768);
    if(!n||n>=32768)return {};
    return std::filesystem::path(path)/L"VoiceBank"/L"keys.txt";
}
}
ControlServer::ControlServer(std::function<unsigned()> selected,std::function<void(unsigned)> select,
    std::function<bool()> echo,std::function<bool()> ready,ReadKeys read,WriteKeys write,
    unsigned short port,std::filesystem::path settings):
    selected_(std::move(selected)),select_(std::move(select)),echo_(std::move(echo)),ready_(std::move(ready)),
    read_(std::move(read)),write_(std::move(write)),port_(port),settings_(settings.empty()?defaultSettings():std::move(settings)){
    restore();thread_=std::thread([this]{run();});
}
ControlServer::~ControlServer(){stop_.store(true);if(thread_.joinable())thread_.join();}
const char* ControlServer::status() const noexcept {
    switch(state_.load()){case 1:return "http://127.0.0.1:17845/control.html";case -1:return "Control HTTP: port unavailable";default:return "Control HTTP: starting";}
}
void ControlServer::restore(){
    if(settings_.empty())return;
    std::ifstream f(settings_);std::string line;KeyMap k{};
    if(std::getline(f,line)&&parseKeys(line,k))write_(k);
}
bool ControlServer::save(const KeyMap& keys){
    if(settings_.empty())return false;
    std::error_code ec;std::filesystem::create_directories(settings_.parent_path(),ec);if(ec)return false;
    auto temp=settings_;temp+=L".tmp";
    {std::ofstream f(temp,std::ios::trunc);if(!f)return false;f<<csv(keys)<<'\n';f.close();if(!f)return false;}
    if(!MoveFileExW(temp.c_str(),settings_.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){std::filesystem::remove(temp,ec);return false;}
    return true;
}
std::string ControlServer::dispatch(const std::string& request){
    auto bad=[](int c,const char* reason){return response(c,reason,"text/plain; charset=utf-8",reason);};
    std::istringstream in(request);std::string line,method,path,version;
    if(!std::getline(in,line))return bad(400,"Bad Request");
    {std::istringstream first(line);std::string extra;if(!(first>>method>>path>>version)||(first>>extra)||version!="HTTP/1.1")return bad(400,"Bad Request");}
    std::string host,origin,marker;bool hasHost=false,hasOrigin=false,hasMarker=false;
    while(std::getline(in,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back();if(line.empty())break;
        auto i=line.find(':');if(i==std::string::npos)return bad(400,"Bad Request");
        auto key=line.substr(0,i);std::transform(key.begin(),key.end(),key.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        auto value=line.substr(i+1);auto p=value.find_first_not_of(" \t");value=p==std::string::npos?"":value.substr(p);
        if(key=="host"){if(hasHost)return bad(400,"Bad Request");hasHost=true;host=value;}
        if(key=="origin"){if(hasOrigin)return bad(400,"Bad Request");hasOrigin=true;origin=value;}
        if(key=="x-voicebank"){if(hasMarker)return bad(400,"Bad Request");hasMarker=true;marker=value;}
        if(key=="transfer-encoding"||(key=="content-length"&&value!="0"))return bad(400,"Bad Request");
    }
    const std::string expected="127.0.0.1:"+std::to_string(port_);
    if(host!=expected||(hasOrigin&&origin!="http://"+expected))return bad(403,"Forbidden");
    if(method=="GET"){
        if(path=="/"||path=="/control.html")return response(200,"OK","text/html; charset=utf-8",kControlHtml);
        if(path=="/api/state")return response(200,"OK","application/json","{\"selected\":"+std::to_string(selected_())+",\"echo\":"+(echo_()?"true":"false")+",\"ready\":"+(ready_()?"true":"false")+",\"keys\":["+csv(read_())+"]}");
        return bad(404,"Not Found");
    }
    if(method!="POST")return bad(405,"Method Not Allowed");
    if(marker!="1")return bad(403,"Forbidden");
    if(path.rfind("/api/voice/",0)==0){int slot;if(!parseInt(path.substr(11),slot)||slot<0||slot>4)return bad(400,"Invalid voice");select_(static_cast<unsigned>(slot));return response(200,"OK","application/json","{\"ok\":true}");}
    if(path.rfind("/api/keys/",0)==0){KeyMap k{};if(!parseKeys(path.substr(10),k))return bad(400,"Invalid or duplicate keys");if(!save(k))return bad(500,"Save failed");if(!write_(k))return bad(500,"Apply failed");return response(200,"OK","application/json","{\"ok\":true}");}
    return bad(404,"Not Found");
}
void ControlServer::run(){
    WSADATA w{};if(WSAStartup(MAKEWORD(2,2),&w)!=0){state_=-1;return;}
    SOCKET listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    BOOL exclusive=TRUE;
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(port_);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(listener==INVALID_SOCKET||setsockopt(listener,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive))==SOCKET_ERROR||bind(listener,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==SOCKET_ERROR||listen(listener,4)==SOCKET_ERROR){
        state_=-1;if(listener!=INVALID_SOCKET)closesocket(listener);WSACleanup();return;
    }
    state_=1;
    while(!stop_.load()){
        fd_set f;FD_ZERO(&f);FD_SET(listener,&f);timeval tv{0,100000};
        if(select(0,&f,nullptr,nullptr,&tv)<=0)continue;
        SOCKET client=accept(listener,nullptr,nullptr);if(client==INVALID_SOCKET)continue;
        DWORD timeout=250;setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
        std::string request;char chunk[2048];auto deadline=GetTickCount64()+1000;
        while(!stop_.load()&&request.size()<8192&&GetTickCount64()<deadline&&request.find("\r\n\r\n")==std::string::npos){int n=recv(client,chunk,sizeof(chunk),0);if(n<=0)break;request.append(chunk,n);}
        if(request.size()<8192&&request.find("\r\n\r\n")!=std::string::npos){
            std::string out;try{out=dispatch(request);}catch(...){out=response(500,"Internal Error","text/plain","Internal Error");}
            size_t offset=0;while(offset<out.size()&&!stop_.load()){int n=send(client,out.data()+offset,static_cast<int>(out.size()-offset),0);if(n<=0)break;offset+=n;}
        }
        closesocket(client);
    }
    closesocket(listener);WSACleanup();state_=0;
}
}
