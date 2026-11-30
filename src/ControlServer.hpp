#pragma once
#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <thread>
#include <string>
namespace voicebank {
using KeyMap=std::array<int,6>;
class ControlServer {
public:
    using ReadKeys=std::function<KeyMap()>;
    using WriteKeys=std::function<bool(const KeyMap&)>;
    ControlServer(std::function<unsigned()> selected,std::function<void(unsigned)> select,
                  std::function<bool()> echo,std::function<bool()> ready,ReadKeys read,WriteKeys write,
                  unsigned short port=17845,std::filesystem::path settings={});
    ~ControlServer();
    const char* status() const noexcept;
    ControlServer(const ControlServer&)=delete;
private:
    std::function<unsigned()> selected_;
    std::function<void(unsigned)> select_;
    std::function<bool()> echo_,ready_;
    ReadKeys read_;
    WriteKeys write_;
    unsigned short port_;
    std::filesystem::path settings_;
    std::atomic<int> state_{0};
    std::atomic<bool> stop_{false};
    std::thread thread_;
    void run();
    bool save(const KeyMap& keys);
    void restore();
    std::string dispatch(const std::string& request);
};
}
