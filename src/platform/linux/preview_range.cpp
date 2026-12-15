#include "preview_range.hpp"
#include <link.h>
#include <cstdint>
#include <cstring>

namespace audition {
namespace {
// The Linux module has no local symbols. Require two independent MEpeaks
// projections to reference the same pair of adjacent, writable doubles.
uintptr_t findRange(const unsigned char* code,size_t length) {
    uintptr_t first{},second{};
#if defined(__x86_64__)
    for(size_t i=0;i+56<=length;++i) {
        auto p=code+i;
        if(*p!=0xf2 || std::memcmp(p,"\xf2\x0f\x10\x15",4) ||
           std::memcmp(p+8,"\xf2\x0f\x10\x0d",4) || std::memcmp(p+4,p+12,4)) continue;
        // Adjacent RIP-relative loads with equal displacements. The forward
        // conversion divides by (end-begin), the inverse adds begin back.
        const bool forward=!std::memcmp(p+(p[17]==0x04?25:26),"\xf2\x0f\x5c\xca\xf2\x0f\x5c\xc2\xf2\x0f\x5e\xc1",12);
        const bool inverse=!std::memcmp(p+21,"\xf2\x0f\x5c\xca\xf2\x0f\x59\xc1",8) &&
            !std::memcmp(p+37,"\xf2\x0f\x5e\xc1\x66\x0f\xef\xc9\xf2\x0f\x58\xc2",12);
        if(!forward && !inverse) continue;
        int32_t displacement;
        std::memcpy(&displacement,p+4,sizeof(displacement));
        auto addr=reinterpret_cast<uintptr_t>(p+8)+displacement;
        auto& match=forward?first:second;
        if(match && match!=addr) return 0;
        match=addr;
    }
#elif defined(__aarch64__)
    for(size_t i=0;i+36<=length;i+=4) {
        uint32_t op[9];
        std::memcpy(op,code+i,sizeof(op));
        // ADRP + ADD, two LDRs and the normalized time-to-pixel operations
        // for the selection and the waveform. Decode the page at runtime.
        if((op[0]&0x9f00001f)!=0x90000000 || (op[2]&0xffc003ff)!=0x91000000 ||
           op[8]!=0x1e610800) continue;
        const bool selection=op[3]==0xfd401803 && op[4]==0xfd401c02 &&
            op[5]==0x1e633800 && op[6]==0x1e633842 && op[7]==0x1e621800;
        const bool waveform=op[3]==0xfd401804 && op[4]==0xfd401c03 &&
            op[5]==0x1e643800 && op[6]==0x1e643863 && op[7]==0x1e631800;
        if(!selection && !waveform) continue;
        const int pages=int(((op[0]>>5)&0x7ffff)<<2 | ((op[0]>>29)&3));
        const auto page=reinterpret_cast<uintptr_t>(code+i)&~uintptr_t(4095);
        auto addr=page+intptr_t((pages^0x100000)-0x100000)*4096+((op[2]>>10)&4095)+48;
        auto& match=selection?first:second;
        if(match && match!=addr) return 0;
        match=addr;
    }
#endif
    return first==second?first:0;
}
}
PreviewRange locatePreviewRange() {
    PreviewRange result;
    dl_iterate_phdr([](dl_phdr_info* module,size_t,void* out){
        auto path=module->dlpi_name;
        auto leaf=std::strrchr(path,'/');
        if(std::strcmp(leaf?leaf+1:path,"reaper_explorer.so")) return 0;
        uintptr_t addr{};
        for(int i=0;i<module->dlpi_phnum;++i) {
            const auto& p=module->dlpi_phdr[i];
            if(p.p_type!=PT_LOAD || (p.p_flags&(PF_R|PF_X))!=(PF_R|PF_X)) continue;
            addr=findRange(reinterpret_cast<const unsigned char*>(module->dlpi_addr+p.p_vaddr),p.p_memsz);
            if(addr) break;
        }
        if(!addr || addr%alignof(double)) return 1;
        for(int i=0;i<module->dlpi_phnum;++i) {
            const auto& p=module->dlpi_phdr[i];
            if(p.p_type!=PT_LOAD || (p.p_flags&(PF_R|PF_W))!=(PF_R|PF_W)) continue;
            const auto base=module->dlpi_addr+p.p_vaddr;
            if(addr>=base && addr+2*sizeof(double)<=base+p.p_memsz)
                *static_cast<PreviewRange*>(out)={reinterpret_cast<const void*>(addr),
                                                 reinterpret_cast<const void*>(addr+sizeof(double))};
        }
        return 1;
    },&result);
    return result;
}
}
