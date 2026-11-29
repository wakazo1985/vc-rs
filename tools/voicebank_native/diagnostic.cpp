// Optional hardware test, not used by the VST3. No Python, ONNX, or GPU fixtures.
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
using U=uint64_t;
constexpr unsigned rate=48000;
void require(bool x,const char* s){if(!x)throw std::runtime_error(s);}
struct Library{
 HMODULE handle=nullptr;
 explicit Library(const fs::path& p){
  handle=LoadLibraryExW(fs::absolute(p).c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if(!handle)throw std::runtime_error("DLL load failed, Win32 error "+std::to_string(GetLastError()));
 }
 ~Library(){if(handle)FreeLibrary(handle);}
 template<class T>T get(const char* name){auto p=GetProcAddress(handle,name);if(!p)throw std::runtime_error(std::string("Missing export ")+name);return reinterpret_cast<T>(p);}
};
struct API{
 Library lib;
 using Create=void*(*)(const char*,char*,size_t);
 using Destroy=void(*)(void*);
 using Select=bool(*)(void*,unsigned);
 using Reset=void(*)(void*);
 using Process=void(*)(void*,const float*,float*,size_t);
 using Counters=bool(*)(void*,U*,size_t);
 using Delay=unsigned(*)();
 using Verify=bool(*)(const char*,char*,size_t);
 Create create;Destroy destroy;Select select;Reset reset;Process process;Counters counters;Delay delay;Verify verify;
 explicit API(const fs::path& path):lib(path),create(lib.get<Create>("voicebank_create")),destroy(lib.get<Destroy>("voicebank_destroy")),select(lib.get<Select>("voicebank_select")),reset(lib.get<Reset>("voicebank_reset")),process(lib.get<Process>("voicebank_process")),counters(lib.get<Counters>("voicebank_get_counters")),delay(lib.get<Delay>("voicebank_scheduled_delay_samples")),verify(lib.get<Verify>("voicebank_verify_models")){}
};
struct Engine{
 API& a;void* p=nullptr;
 Engine(API& a,const fs::path& root):a(a){std::array<char,16384> err{};auto path=root.u8string();p=a.create(path.c_str(),err.data(),err.size());if(!p)throw std::runtime_error(err.data());}
 ~Engine(){if(p)a.destroy(p);}
 std::array<U,6> counts(){std::array<U,6> c{};require(a.counters(p,c.data(),c.size()),"counter failure");return c;}
};
template<class T>T read(std::istream& f){T v{};f.read(reinterpret_cast<char*>(&v),sizeof(v));require(bool(f),"truncated WAV");return v;}
std::vector<float> load_wav(const fs::path& path){
 std::ifstream f(path,std::ios::binary);require(bool(f),"WAV missing");
 require(read<uint32_t>(f)==0x46464952,"RIFF required");(void)read<uint32_t>(f);require(read<uint32_t>(f)==0x45564157,"WAVE required");
 bool fmt=false;std::vector<float> data;
 while(f.peek()!=EOF){
  auto tag=read<uint32_t>(f),size=read<uint32_t>(f);
  require(size<=100000000,"WAV chunk too large");auto start=f.tellg();
  if(tag==0x20746d66){
   require(size>=16,"invalid fmt");
   auto encoding=read<uint16_t>(f),channels=read<uint16_t>(f);auto hz=read<uint32_t>(f);
   (void)read<uint32_t>(f);auto align=read<uint16_t>(f),bits=read<uint16_t>(f);
   require(encoding==1&&channels==1&&hz==rate&&align==2&&bits==16,"48kHz mono PCM16 WAV required");fmt=true;
  }else if(tag==0x61746164){
   require(fmt&&size%2==0,"invalid data");data.resize(size/2);
   for(auto& x:data)x=read<int16_t>(f)/32768.f;
   break;
  }
  f.seekg(start+std::streamoff(size+(size&1)));require(bool(f),"invalid WAV offset");
 }
 require(data.size()>=rate*3,"use at least 3 seconds of speech");return data;
}
template<class T>void put(std::ostream& f,T x){f.write(reinterpret_cast<const char*>(&x),sizeof(x));}
void save_wav(const fs::path& path,const std::vector<float>& data){
 std::ofstream f(path,std::ios::binary);require(bool(f),"cannot write WAV");
 uint32_t bytes=uint32_t(data.size()*2);
 put(f,0x46464952u);put(f,36u+bytes);put(f,0x45564157u);put(f,0x20746d66u);put(f,16u);
 put(f,uint16_t(1));put(f,uint16_t(1));put(f,rate);put(f,rate*2);put(f,uint16_t(2));put(f,uint16_t(16));put(f,0x61746164u);put(f,bytes);
 for(float x:data)put(f,int16_t(std::lround(std::clamp(x,-1.f,32767.f/32768.f)*32768)));
 require(bool(f),"WAV write failed");
}
struct TimerResolution{TimerResolution(){timeBeginPeriod(1);}~TimerResolution(){timeEndPeriod(1);}};
double ms(Clock::duration d){return std::chrono::duration<double,std::milli>(d).count();}
int wmain(int argc,wchar_t** argv){
 try{
  if(argc==2&&std::wstring(argv[1])==L"--verify-models"){
   auto base=fs::absolute(argv[0]).parent_path().parent_path()/L"VoiceBank.vst3";
   API a(base/L"Contents/x86_64-win/voicebank_core.dll");
   auto path=base.u8string();std::array<char,16384> err{};
   const bool ok=a.verify(path.c_str(),err.data(),err.size());
   std::cout<<err.data()<<std::endl;
   if(!ok) return 2;
   std::cout<<"ALL_11_ORIGINAL_MODELS_PASS; no GPU inference exercised\n";return 0;
  }
  if(argc==4&&std::wstring(argv[1])==L"--smoke"){
   API a(argv[2]);Library vst(argv[3]);
   (void)vst.get<FARPROC>("GetPluginFactory");
   require(a.delay()>0&&a.delay()<=2400,"invalid native delay");
   std::cout<<"DLL_LOAD_AND_EXPORTS_PASS; GPU inference not exercised\n";return 0;
  }
  require(argc==5,"Usage: VoiceBank_Diagnostic <core.dll> <VoiceBank.vst3 bundle folder> <48k mono PCM16 WAV> <output folder>");
  API a(argv[1]);auto src=load_wav(argv[3]);fs::path out=argv[4];fs::create_directories(out);
  Engine engine(a,argv[2]);TimerResolution timer;
  auto delay=a.delay();require(delay>0&&delay<=2400,"invalid scheduled delay");
  std::ofstream log(out/"realtime.csv");require(bool(log),"log open failed");
  log<<"slot,block,scheduled_delay_samples,callback_p99_ms,callback_max_ms,callback_budget_misses,input_overrun,output_overrun,underrun_samples,late_samples,worker_failures,discontinuities,rms,clipped_samples,nonfinite,pass\n";
  bool all=true;
  for(unsigned block:{128u,256u,512u}){
   size_t length=std::min<size_t>(src.size(),rate*5);length=length/block*block;
   for(unsigned slot=0;slot<4;++slot){
    a.reset(engine.p);require(a.select(engine.p,slot),"select failed");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto before=engine.counts();
    std::vector<float> result(length);std::vector<double> timings;timings.reserve(length/block);
    auto start=Clock::now();U misses=0;
    for(size_t pos=0;pos<length;pos+=block){
     auto target=start+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(pos)/rate));
     std::this_thread::sleep_until(target);
     auto t=Clock::now();a.process(engine.p,src.data()+pos,result.data()+pos,block);
     auto elapsed=ms(Clock::now()-t);timings.push_back(elapsed);misses+=elapsed>1000.*block/rate;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto after=engine.counts();for(size_t i=0;i<after.size();++i)after[i]-=before[i];
    double sum=0;U clipped=0,nonfinite=0;
    for(float x:result){if(!std::isfinite(x)){++nonfinite;continue;}sum+=double(x)*x;clipped+=std::abs(x)>=1;}
    double rms=std::sqrt(sum/result.size());
    std::sort(timings.begin(),timings.end());double p99=timings[size_t((timings.size()-1)*.99)];
    bool pass=nonfinite==0&&clipped==0&&rms>1e-5&&misses==0&&std::all_of(after.begin(),after.end(),[](U v){return v==0;});
    all&=pass;
    log<<"F"<<slot+6<<","<<block<<","<<delay<<","<<p99<<","<<timings.back()<<","<<misses;
    for(U v:after)log<<","<<v;
    log<<","<<rms<<","<<clipped<<","<<nonfinite<<","<<pass<<"\n";log.flush();
    for(float& x:result)if(!std::isfinite(x))x=0;
    save_wav(out/("F"+std::to_string(slot+6)+"_"+std::to_string(block)+".wav"),result);
    std::cout<<"F"<<slot+6<<" block="<<block<<" callback and continuity "<<(pass?"PASS":"FAIL")<<"\n";
   }
  }
  std::cout<<"Physical microphone-to-output latency: NOT MEASURED. Requires separate loopback test. Quality listening and comparison required.\n";
  return all?0:2;
 }catch(const std::exception& e){std::cerr<<"DIAGNOSTIC_FAIL "<<e.what()<<"\n";return 1;}
}
