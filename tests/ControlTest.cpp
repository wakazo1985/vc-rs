#include "ControlServer.hpp"
#include <iostream>
#include <atomic>
#include <mutex>
int main(int argc,char** argv){
    if(argc!=2)return 2;
    std::atomic<unsigned> slot{0};std::mutex mutex;voicebank::KeyMap keys{118,119,120,121,122,123};
    voicebank::ControlServer s([&]{return slot.load();},[&](unsigned v){slot=v;},[]{return false;},[]{return true;},[&]{std::lock_guard<std::mutex> l(mutex);return keys;},[&](const voicebank::KeyMap& k){std::lock_guard<std::mutex> l(mutex);keys=k;return true;},17846,std::filesystem::path(argv[1]));
    std::string line;std::getline(std::cin,line);return 0;
}
