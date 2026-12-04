#pragma once
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>
#include <chrono>
namespace voicebank {
// Explicit opt-in, bounded 60 s paired mono float capture. The callback
// never allocates, blocks, opens a file or invokes an external process.
class DiagnosticCapture {
  mutable std::mutex mutex_;
  std::atomic<bool> active_{false};
  std::atomic<uint32_t> rate_{48000};
  std::atomic<uint64_t> skipped_{0};
  std::vector<float> input_,output_;
  size_t used_=0,capacity_=0;
  uint32_t captureRate_=0;
  int64_t startMs_=0,stopMs_=0;
  const char* reason_="not_started";
  static int64_t Now()noexcept{return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
  void StopLocked(const char* why)noexcept{if(active_.exchange(false)){stopMs_=Now();reason_=why;}}
  static void U16(std::ofstream& f,uint16_t v){const char b[]={char(v),char(v>>8)};f.write(b,2);}
  static void U32(std::ofstream& f,uint32_t v){const char b[]={char(v),char(v>>8),char(v>>16),char(v>>24)};f.write(b,4);}
  static bool Wav(const std::filesystem::path& path,const std::vector<float>& samples,size_t n,uint32_t rate){
    std::ofstream f(path,std::ios::binary|std::ios::trunc);
    const uint32_t bytes=static_cast<uint32_t>(n*sizeof(float));
    f.write("RIFF",4);U32(f,48+bytes);f.write("WAVEfmt ",8);U32(f,16);
    U16(f,3);U16(f,1);U32(f,rate);U32(f,rate*4);U16(f,4);U16(f,32);
    f.write("fact",4);U32(f,4);U32(f,static_cast<uint32_t>(n));
    f.write("data",4);U32(f,bytes);f.write(reinterpret_cast<const char*>(samples.data()),bytes);
    f.flush();return bool(f);
  }
public:
  void SetRate(double r)noexcept{rate_.store(r>=8000&&r<=192000?static_cast<uint32_t>(r):0,std::memory_order_relaxed);}
  bool Start(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(active_.load())return false;
    const auto rate=rate_.load();if(!rate)return false;
    try{
      std::vector<float> in(static_cast<size_t>(rate)*60),out(in.size());
      input_.swap(in);output_.swap(out);
      capacity_=input_.size();used_=0;captureRate_=rate;skipped_=0;startMs_=Now();stopMs_=0;reason_="recording";
      active_.store(true,std::memory_order_release);return true;
    }catch(...){return false;}
  }
  void Stop(){std::lock_guard<std::mutex> lock(mutex_);StopLocked("manual");}
  bool Active()const noexcept{return active_.load(std::memory_order_acquire);}
  template<class Sample> std::unique_lock<std::mutex> Begin(Sample** input,int channels,int frames)noexcept{
    if(!Active()||frames<=0)return {};
    std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
    if(!lock){skipped_.fetch_add(frames,std::memory_order_relaxed);return {};}
    if(!Active())return {};
    if(rate_.load()!=captureRate_){StopLocked("sample_rate_changed");return {};}
    const auto count=std::min(static_cast<size_t>(frames),capacity_-used_);
    for(size_t i=0;i<count;++i)
      input_[used_+i]=channels<=0?0.f:channels==1?static_cast<float>(input[0][i]):static_cast<float>((input[0][i]+input[1][i])*0.5);
    return lock;
  }
  template<class Sample> void Finish(std::unique_lock<std::mutex>& lock,Sample** output,int channels,int frames)noexcept{
    if(!lock.owns_lock())return;
    const auto count=std::min(static_cast<size_t>(frames),capacity_-used_);
    for(size_t i=0;i<count;++i)output_[used_+i]=channels>0?static_cast<float>(output[0][i]):0.f;
    used_+=count;if(used_==capacity_)StopLocked("60_second_limit");
    lock.unlock();
  }
  std::string State(){
    std::lock_guard<std::mutex> lock(mutex_);
    return std::string("{\"active\":")+(Active()?"true":"false")+",\"frames\":"+std::to_string(used_)+",\"sample_rate\":"+std::to_string(captureRate_)+",\"skipped_frames\":"+std::to_string(skipped_.load())+",\"reason\":\""+reason_+"\"}";
  }
  bool Export(const std::filesystem::path& dir){
    std::lock_guard<std::mutex> lock(mutex_);
    if(Active()||!used_)return false;
    if(!Wav(dir/"input.wav",input_,used_,captureRate_)||!Wav(dir/"output.wav",output_,used_,captureRate_))return false;
    std::ofstream f(dir/"capture.txt",std::ios::binary);
    f<<"start_unix_ms="<<startMs_<<"\nstop_unix_ms="<<stopMs_<<"\nsample_rate="<<captureRate_<<"\nframes="<<used_<<"\nskipped_frames="<<skipped_.load()<<"\nstop_reason="<<reason_<<"\nformat=mono float32; same callback timeline; no delay compensation\n";
    f.flush();return bool(f);
  }
};
}
