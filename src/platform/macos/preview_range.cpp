#include "preview_range.hpp"
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <cstring>

namespace audition {
// REAPER ships the local symbol names for the two MEpeaks view limits.
// They are not exported by dlsym. Only inspect the already loaded image.
PreviewRange locatePreviewRange() {
    for(uint32_t i=0;i<_dyld_image_count();++i) {
        const char* path=_dyld_get_image_name(i);
        const char* name=path?std::strrchr(path,'/'):nullptr;
        if(!name || std::strcmp(name+1,"reaper_explorer.dylib")) continue;
        auto header=reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(i));
        if(!header || header->magic!=MH_MAGIC_64) return {};
        const segment_command_64 *data=nullptr,*link=nullptr;
        const symtab_command* table=nullptr;
        auto cmd=reinterpret_cast<const load_command*>(header+1);
        for(uint32_t j=0;j<header->ncmds;++j) {
            if(cmd->cmd==LC_SEGMENT_64) {
                auto seg=reinterpret_cast<const segment_command_64*>(cmd);
                if(!std::strcmp(seg->segname,SEG_DATA)) data=seg;
                if(!std::strcmp(seg->segname,SEG_LINKEDIT)) link=seg;
            } else if(cmd->cmd==LC_SYMTAB) table=reinterpret_cast<const symtab_command*>(cmd);
            cmd=reinterpret_cast<const load_command*>(reinterpret_cast<const char*>(cmd)+cmd->cmdsize);
        }
        if(!data || !link || !table) return {};
        const auto slide=_dyld_get_image_vmaddr_slide(i);
        const auto base=link->vmaddr+slide-link->fileoff;
        auto inside=[&](uint64_t offset,uint64_t size){
            return offset>=link->fileoff && offset+size<=link->fileoff+link->filesize;
        };
        if(!inside(table->symoff,table->nsyms*sizeof(nlist_64)) ||
           !inside(table->stroff,table->strsize)) return {};
        auto symbols=reinterpret_cast<const nlist_64*>(base+table->symoff);
        auto strings=reinterpret_cast<const char*>(base+table->stroff);
        constexpr char first[]="__ZL13g_dispextents.0",last[]="__ZL13g_dispextents.1";
        PreviewRange range;
        for(uint32_t k=0;k<table->nsyms;++k) {
            const auto& symbol=symbols[k];
            const auto offset=symbol.n_un.n_strx;
            const auto addr=symbol.n_value;
            if(offset+sizeof(first)>table->strsize || (symbol.n_type&N_TYPE)!=N_SECT ||
               addr%alignof(double) || addr<data->vmaddr ||
               addr>data->vmaddr+data->vmsize-sizeof(double)) continue;
            if(!std::memcmp(strings+offset,first,sizeof(first))) range.begin=reinterpret_cast<const void*>(addr+slide);
            if(!std::memcmp(strings+offset,last,sizeof(last))) range.end=reinterpret_cast<const void*>(addr+slide);
        }
        return range;
    }
    return {};
}
}
