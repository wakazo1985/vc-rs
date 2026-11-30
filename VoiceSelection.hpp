#pragma once
// Application selection only. No audio processing or custom model loader.
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include "VoiceProfiles.hpp"

namespace voicebank {
struct ModelFiles {
    std::string pth;
    std::string index;
};

inline std::optional<ModelFiles> resolveModel(const std::filesystem::path& root, unsigned slot, std::string& error)
{
    if(slot<1 || slot>profiles.size()) {error="Invalid character";return std::nullopt;}
    const auto& p=profiles[slot-1];
    const auto folder=root/std::filesystem::u8path(p.folder);
    std::error_code ec;
    ModelFiles files;
    std::filesystem::directory_iterator it(folder,ec),end;
    if(ec){error="Character model folder not accessible: "+folder.u8string();return std::nullopt;}
    for(;it!=end;it.increment(ec)){
        if(ec)break;
        if(!it->is_regular_file(ec)){if(ec)break;continue;}
        const auto path=it->path();
        auto ext=path.extension().u8string();
        auto* target=ext==".pth"?&files.pth:ext==".index"?&files.index:nullptr;
        if(!target)continue;
        // D is the specified original name. Other source archives have no verified extracted name.
        if(slot==2 && path.filename().u8string()!=(ext==".pth"?"D.pth":"D.index"))continue;
        if(!target->empty()){error="Multiple candidate "+ext+" files: "+folder.u8string();return std::nullopt;}
        *target=path.u8string();
    }
    if(ec||files.pth.empty()||files.index.empty()){
        error="Original PTH/INDEX not found: "+folder.u8string();return std::nullopt;
    }
    error.clear();
    return files;
}

// Selection semantics: original does not replace the currently loaded model.
// Repeating a selection, or returning from original to the same model, is not a reload.
class SelectionState {
    unsigned selected_=0,loaded_=0;
public:
    unsigned selected() const noexcept{return selected_;}
    unsigned loaded() const noexcept{return loaded_;}
    bool needsModel(unsigned slot) const noexcept{return slot>0&&slot<=profiles.size()&&slot!=loaded_;}
    void commit(unsigned slot) noexcept {
        selected_=slot;
        if(slot)loaded_=slot;
    }
    void invalidateModel() noexcept{loaded_=0;}
};
}
