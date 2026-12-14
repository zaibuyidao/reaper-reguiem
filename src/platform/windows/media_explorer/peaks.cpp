#include "peaks.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#pragma comment(lib,"advapi32.lib")
#include <objbase.h>
#pragma comment(lib,"ole32.lib")
#include "reaper_plugin.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace requiem {
namespace {
using Clock = std::chrono::steady_clock;
constexpr unsigned kBins = 512;
constexpr size_t kEntries = 4096;  // <17 MiB of envelope samples at 512 buckets
constexpr auto kRecheck = std::chrono::seconds(5);
constexpr auto kRetry = std::chrono::seconds(20);

std::string utf8(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(n, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.c_str(), -1, s.data(), n, nullptr, nullptr)) return {};
    s.pop_back();
    return s;
}
std::wstring wide(const char* value) {
    if (!value) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, nullptr, 0);
    if (n < 2) return {};
    std::wstring result(n, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, result.data(), n)) return {};
    result.pop_back();
    return result;
}

struct Stamp {
    uint64_t size = 0, time = 0;
    bool operator==(const Stamp& b) const { return size == b.size && time == b.time; }
};

Stamp stamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr)) return {};
    if (attr.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE |
        FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) return {};
    return {(uint64_t(attr.nFileSizeHigh) << 32) | attr.nFileSizeLow,
            (uint64_t(attr.ftLastWriteTime.dwHighDateTime) << 32) | attr.ftLastWriteTime.dwLowDateTime};
}

bool fixedDisk(const std::wstring& path) {
    const size_t offset = path.compare(0,4,L"\\\\?\\") == 0 ? 4 : 0;
    if (path.size() < offset+3 || path[offset+1] != L':') return false;
    wchar_t root[] = {path[offset], L':', L'\\', 0};
    const UINT type = GetDriveTypeW(root);
    return type == DRIVE_FIXED || type == DRIVE_RAMDISK;
}
int driveLetter(const std::wstring& path) {
    size_t offset = path.compare(0,4,L"\\\\?\\") == 0 ? 4 : 0;
    if (path.size()<offset+3 || path[offset+1]!=L':') return -1;
    wchar_t c=path[offset];
    if(c>=L'a' && c<=L'z') c-=L'a'-L'A';
    return c>=L'A' && c<=L'Z' ? c-L'A' : -1;
}

// Delay potentially slow path I/O to the worker. The known Windows hashing
// convention is enabled only after two live SDK results match byte-for-byte.
// SHA1 here identifies REAPER filenames and is not used for authentication.
std::wstring hashSuffix(std::string path) {
    if (path.empty()) return {};
    for (char& c : path) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    BYTE digest[20]{};
    DWORD size = sizeof(digest);
    if (!CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return {};
    const bool ok = CryptCreateHash(provider,CALG_SHA1,0,0,&hash) &&
        CryptHashData(hash,reinterpret_cast<const BYTE*>(path.data()),static_cast<DWORD>(path.size()),0) &&
        CryptGetHashParam(hash,HP_HASHVAL,digest,&size,0) && size == sizeof(digest);
    if (hash) CryptDestroyHash(hash);
    CryptReleaseContext(provider,0);
    if (!ok) return {};
    static constexpr wchar_t hex[] = L"0123456789abcdef";
    std::wstring encoded;
    for (BYTE value : digest) { encoded += hex[value >> 4]; encoded += hex[value & 15]; }
    return L"\\" + encoded.substr(0,2) + L"\\" + encoded + L".reapeaks";
}

std::wstring centralDirectory(void* (*fn)(const char*), bool& localStore) {
    auto getIni = reinterpret_cast<const char*(*)()>(fn("get_ini_file"));
    auto resolve = reinterpret_cast<void(*)(const char*,char*,int,bool)>(fn("GetPeakFileNameEx"));
    localStore=false;
    if (!getIni || !resolve) return {};
    const auto ini = wide(getIni());
    if (!fixedDisk(ini)) return {};
    const auto mode=GetPrivateProfileIntW(L"REAPER",L"altpeaks",0,ini.c_str());
    if (!mode) { localStore=true; return {}; }
    if (mode!=1) return {};
    wchar_t alt[32768]{};
    GetPrivateProfileStringW(L"REAPER",L"altpeakspath",L"",alt,32768,ini.c_str());
    if (!fixedDisk(alt)) return {}; // the SDK lookup itself must not probe a slow share on the main thread
    auto parent = ini.substr(0,ini.find_last_of(L"/\\")+1);
    std::wstring result;
    for (auto marker : {L"Requiem_PeakProbe_A.wav", L"Requiem_ÉProbe_B.wav"}) {
        const auto input = utf8(parent+marker);
        const auto expected = hashSuffix(input);
        if (expected.empty()) return {};
        char resolved[32768]{};
        resolve(input.c_str(),resolved,sizeof(resolved),false);
        const auto path = wide(resolved);
        if (path.size() <= expected.size() || _wcsicmp(path.c_str()+path.size()-expected.size(),expected.c_str())) return {};
        const auto dir = path.substr(0,path.size()-expected.size());
        if (!result.empty() && dir != result) return {};
        result = dir;
    }
    localStore=!result.empty();
    return result;
}

struct ReadFileHandle {
    HANDLE handle;
    explicit ReadFileHandle(const std::wstring& name) :
        handle(CreateFileW(name.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)) {}
    ~ReadFileHandle() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    bool read(void* dst, DWORD size) {
        DWORD bytes = 0;
        return handle != INVALID_HANDLE_VALUE && ReadFile(handle, dst, size, &bytes, nullptr) && bytes == size;
    }
    bool seek(uint64_t pos) {
        LARGE_INTEGER offset; offset.QuadPart = static_cast<LONGLONG>(pos);
        return SetFilePointerEx(handle, offset, nullptr, FILE_BEGIN) != FALSE;
    }
};

struct StagingSlot {
    std::atomic<bool> busy{false}, cancelled{false};
};
constexpr uint64_t kCopyLimit = 128ull * 1024 * 1024;

struct StagedFile {
    std::shared_ptr<StagingSlot> slot;
    std::wstring dir, audio, externalPeak;
    explicit StagedFile(std::shared_ptr<StagingSlot> state) : slot(std::move(state)) {}
    ~StagedFile() {
        if (!externalPeak.empty()) DeleteFileW(externalPeak.c_str());
        if (!audio.empty()) {
            const auto name=audio.substr(dir.size()+1);
            for(auto suffix:{L".reapeaks",L".reapindex"}) {
                DeleteFileW((audio+suffix).c_str());
                DeleteFileW((dir+L"\\peaks\\"+name+suffix).c_str());
            }
            RemoveDirectoryW((dir+L"\\peaks").c_str());
            DeleteFileW(audio.c_str());
        }
        if (!dir.empty()) RemoveDirectoryW(dir.c_str());
        slot->busy=false;
    }
};

std::shared_ptr<StagedFile> stageCopy(const std::wstring& path, Stamp source,
                                     const std::shared_ptr<StagingSlot>& slot,
                                     const std::atomic<bool>& quit) {
    auto temp=std::make_shared<StagedFile>(slot);
    const size_t dot=path.rfind(L'.');
    if(dot==std::wstring::npos || path.size()-dot>16 || !source.size || source.size>kCopyLimit) return {};
    const auto ext=path.substr(dot+1);
    if(ext.empty() || ext.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")!=std::wstring::npos) return {};
    wchar_t root[MAX_PATH]{};
    DWORD n=GetTempPathW(MAX_PATH,root);
    ULARGE_INTEGER free{};
    if(!n || n>=MAX_PATH || !fixedDisk(root) ||
       !GetDiskFreeSpaceExW(root,&free,nullptr,nullptr) || free.QuadPart<source.size+256ull*1024*1024) return {};
    GUID id{};
    wchar_t guid[40]{};
    if(FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,guid,40)) return {};
    const std::wstring dir=std::wstring(root)+L"Requiem-Waveform-"+guid;
    if(!CreateDirectoryW(dir.c_str(),nullptr)) return {};
    temp->dir=dir;temp->audio=dir+L"\\clip."+ext;
    if(quit || slot->cancelled) return {};
    ReadFileHandle src(path);
    if(src.handle==INVALID_HANDLE_VALUE || quit || slot->cancelled)return {};
    HANDLE dest=CreateFileW(temp->audio.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                            FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(dest==INVALID_HANDLE_VALUE)return {};
    std::vector<char> block(64*1024);
    uint64_t remaining=source.size;
    bool ok=true;
    while(remaining && !quit && !slot->cancelled) {
        const auto amount=static_cast<DWORD>(std::min<uint64_t>(remaining,block.size()));
        DWORD wrote=0;
        if(!src.read(block.data(),amount) || !WriteFile(dest,block.data(),amount,&wrote,nullptr) || wrote!=amount) {ok=false;break;}
        remaining-=amount;
    }
    CloseHandle(dest);
    if(!ok || remaining || quit || slot->cancelled || !(stamp(path)==source))return {};
    return temp;
}

uint32_t little32(const unsigned char* p) {
    uint32_t value;
    std::memcpy(&value, p, sizeof(value));  // Windows x64 is little endian
    return value;
}

// Read a validated native cache on the I/O thread. This avoids entering a
// third-party decoder on slow devices and avoids source opens on warm disks.
// Format reference: https://www.reaper.fm/sdk/reapeaks.txt
bool sidecar(const std::wstring& cacheFile, Stamp source, const std::atomic<bool>& stop, Waveform& out) {
    ReadFileHandle f(cacheFile);
    unsigned char header[18]{};
    if (!f.read(header, sizeof(header)) || std::memcmp(header, "RPK", 3)) return false;
    const int version = header[3], channels = header[4], levels = header[5];
    if ((version != 'N' && version != 'L' && version != 'M') || !channels || levels < 1 || levels > 16) return false;
    const auto rate = little32(header + 6);
    if (!rate || static_cast<uint32_t>(source.size) != little32(header + 14)) return false;
    const auto fileTime = static_cast<int64_t>(source.time / 10000000) - 11644473600LL;
    const int64_t delta = std::llabs(int64_t(static_cast<uint32_t>(fileTime)) - little32(header + 10));
    if (delta > 2 && std::llabs(delta - 3600) > 2) return false;
    struct Level { uint32_t divisor, count; };
    Level mip[16]{};
    if (!f.read(mip, DWORD(levels * sizeof(Level))) || !mip[0].divisor ||
        mip[0].divisor > INT32_MAX || !mip[0].count) return false;
    const unsigned stride = channels * (version == 'M' ? 2 : 4);
    uint64_t offset = sizeof(header) + levels * sizeof(Level), chosenOffset = offset;
    int chosen = 0;
    for (int i = 0; i < levels; ++i) {
        if (!mip[i].divisor || mip[i].divisor > INT32_MAX || !mip[i].count) break; // non-waveform mipmaps follow
        if (mip[i].count >= kBins && mip[i].count <= mip[chosen].count) { chosen = i; chosenOffset = offset; }
        offset += uint64_t(mip[i].count) * stride;
    }
    LARGE_INTEGER fileSize{};
    const auto count = mip[chosen].count;
    const uint64_t bytes = uint64_t(count) * stride;
    if (!GetFileSizeEx(f.handle, &fileSize) || bytes > 32 * 1024 * 1024 ||
        chosenOffset + bytes > static_cast<uint64_t>(fileSize.QuadPart) || !f.seek(chosenOffset)) return false;
    const unsigned bins = std::min(kBins, count);
    out.bins.assign(bins, {});
    out.seconds = double(mip[0].count) * mip[0].divisor / rate;
    out.durationError = double(mip[0].divisor) / rate;
    auto amplitude = [version](int v) {
        if (version != 'L') return static_cast<float>(v) / 32768.0f;
        const int a = std::abs(v);
        if (a <= 24576) return static_cast<float>(v) / 24576.0f;
        return std::copysign(std::exp2(float(a - 24576) / 1024.f), float(v));
    };
    const unsigned perRead = std::max(1u, 16384u / stride);
    std::vector<int16_t> block(perRead * stride / 2);
    for (unsigned first = 0; first < count;) {
        const unsigned n = std::min(perRead, count - first);
        if (stop || !f.read(block.data(), n * stride)) return false;
        for (unsigned i = 0; i < n; ++i) {
            auto& bin = out.bins[static_cast<size_t>(uint64_t(first + i) * bins / count)];
            const auto* sample = block.data() + i * (stride / 2);
            for (int c = 0; c < channels; ++c) {
                const float high = version == 'M' ? std::abs(amplitude(sample[c])) : amplitude(sample[2*c]);
                const float low = version == 'M' ? -high : amplitude(sample[2*c+1]);
                if (low>high) return false;
                bin.high = std::max(bin.high, high);
                bin.low = std::min(bin.low, low);
            }
        }
        first += n;
    }
    return true;
}

struct Probe {
    std::wstring path;
    uint64_t ticket = 0;
    Stamp known;
    bool hasData = false;
};
struct Observed {
    Probe request;
    Stamp source;
    bool local = false;
    Waveform wave;
    std::shared_ptr<StagedFile> staged;
    bool waitForSlot=false;
    bool abandoned=false;
};
}

struct PeakCache::Impl {
    std::wstring central;
    PCM_source* (*open)(const char*, bool) = nullptr;
    void (*destroy)(PCM_source*) = nullptr;
    double (*length)(PCM_source*, bool*) = nullptr;
    int (*channels)(PCM_source*) = nullptr;
    double (*sampleRate)(PCM_source*) = nullptr;
    int (*build)(PCM_source*, int) = nullptr;
    int (*read)(PCM_source*, double, double, int, int, int, double*) = nullptr;
    bool (*mediaExt)(const char*, bool) = nullptr;
    struct Entry {
        Stamp stamp;
        Waveform wave;
        Clock::time_point nextProbe{}, nextAttempt{};
        uint64_t ticket = 0, use = 0;
        bool local = false, waitForSlot = false, checkedType = false, audio = false;
        std::shared_ptr<StagedFile> staged;
    };
    struct Job {
        std::wstring path;
        PCM_source* source = nullptr;
        int channels = 0, points = 0;
        double seconds = 0;
        bool building = false;
        std::shared_ptr<StagedFile> staged;
    } job;
    std::unordered_map<std::wstring, Entry> entries;
    std::vector<std::wstring> visible;
    std::unordered_set<std::wstring> wanted;
    Clock::time_point lastViewChange{};
    uint64_t sequence = 0;
    PeakCacheStats counts;
    // Separate queues keep a stalled SMB/removable device from holding the
    // metadata and cached envelopes of local files behind it.
    std::array<std::thread,2> io;
    std::array<std::wstring,2> scanning;
    std::array<std::atomic<bool>,2> abandonScan{};
    bool localPeakStore=true;
    std::shared_ptr<StagingSlot> slot = std::make_shared<StagingSlot>();
    std::wstring stagingPath;
    std::unordered_set<std::wstring> ioWanted;
    std::array<std::atomic<bool>,26> slowDrives{};
    std::atomic<bool> quit{false};
    std::mutex mutex;
    std::condition_variable ready;
    std::array<std::deque<Probe>,2> requests;
    std::deque<Observed> results;

    // Called under mutex on the UI thread. Only enqueue work here; disk
    // access, including checking for an existing .reapeaks, stays on the worker.
    void probe(const std::wstring& path,Clock::time_point now,bool preview) {
        auto& e=entries[path];
        if(!e.use)e.use=++sequence;
        if (!e.checkedType) { e.audio=accepts(path); e.checkedType=true; }
        if (!e.audio || e.ticket || e.nextProbe>now || (e.waitForSlot && slot->busy)) return;
        e.ticket=++sequence;
        const int drive=driveLetter(path);
        auto& queue=requests[drive<0 || slowDrives[drive].load(std::memory_order_relaxed) ? 1 : 0];
        Probe request{path,e.ticket,e.stamp,!e.wave.bins.empty() || e.staged!=nullptr};
        if(preview) queue.push_front(std::move(request));
        else queue.push_back(std::move(request));
    }
    void worker(unsigned lane) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            Observed r;
            {
                std::unique_lock<std::mutex> lock(mutex);
                ready.wait(lock, [this,lane] { return quit || !requests[lane].empty(); });
                if (quit) return;
                r.request = std::move(requests[lane].front());
                requests[lane].pop_front();
                scanning[lane]=r.request.path;
                abandonScan[lane]=!ioWanted.count(r.request.path);
            }
            r.local = fixedDisk(r.request.path);
            const int drive = driveLetter(r.request.path);
            if (drive>=0) slowDrives[drive].store(!r.local,std::memory_order_relaxed);
            if (!r.local && lane==0) {
                std::lock_guard<std::mutex> lock(mutex);
                if (!quit) requests[1].push_back(std::move(r.request));
                scanning[lane].clear();
                ready.notify_all();
                continue;
            }
            if(!abandonScan[lane]) r.source = stamp(r.request.path);
            if (r.source.size && (!r.request.hasData || !(r.source == r.request.known))) {
                std::vector<std::wstring> choices;
                if (!central.empty()) {
                    const auto suffix = hashSuffix(utf8(r.request.path));
                    if (!suffix.empty()) choices.push_back(central+suffix);
                }
                const auto split = r.request.path.find_last_of(L"/\\");
                choices.push_back(r.request.path+L".reapeaks");
                if (split!=std::wstring::npos)
                    choices.push_back(r.request.path.substr(0,split+1)+L"peaks\\"+r.request.path.substr(split+1)+L".reapeaks");
                for (const auto& choice : choices) {
                    if (quit || abandonScan[lane] || sidecar(choice,r.source,abandonScan[lane],r.wave)) break;
                    r.wave = {};
                }
                if (!r.local && r.wave.bins.empty() && !quit && !abandonScan[lane] && r.source.size<=kCopyLimit && localPeakStore) {
                    bool run=false;
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        if (ioWanted.count(r.request.path)) {
                            r.waitForSlot=slot->busy.exchange(true);
                            if (!r.waitForSlot) { stagingPath=r.request.path; slot->cancelled=false; run=true; }
                        }
                    }
                    if (run) {
                        r.staged=stageCopy(r.request.path,r.source,slot,quit);
                        std::lock_guard<std::mutex> lock(mutex);
                        stagingPath.clear();
                    }
                }
            }
            std::lock_guard<std::mutex> lock(mutex);
            r.abandoned=abandonScan[lane];
            scanning[lane].clear();
            if (!quit) results.push_back(std::move(r));
        }
    }
    void forgetSource() {
        if (job.source) {
            if (job.building) build(job.source, 2);
            destroy(job.source);
        }
        job = {};
    }
    void fail(Entry& e) {
        ++counts.failures;
        e.nextAttempt = Clock::now() + kRetry;
        if (!e.local) e.nextProbe=e.nextAttempt;
        forgetSource();
        e.staged.reset();
    }
    bool accepts(const std::wstring& path) const {
        const auto dot=path.find_last_of(L'.');
        if(dot==std::wstring::npos) return false;
        auto ext=utf8(path.substr(dot+1));
        return !ext.empty() && _stricmp(ext.c_str(),"mid") && _stricmp(ext.c_str(),"midi") &&
               mediaExt(ext.c_str(),false);
    }
    bool start(const std::wstring& path, Entry& entry) {
        auto name = utf8(path);
        job.path = path;
        job.staged = entry.staged;
        if (job.staged) {
            name=utf8(job.staged->audio);
            if (!central.empty()) {
                auto suffix=hashSuffix(name);
                if (!suffix.empty()) {
                    auto owned=central+suffix;
                    // Unique staged path; only remove a cache we created.
                    if (GetFileAttributesW(owned.c_str())==INVALID_FILE_ATTRIBUTES &&
                        (GetLastError()==ERROR_FILE_NOT_FOUND || GetLastError()==ERROR_PATH_NOT_FOUND))
                        job.staged->externalPeak=std::move(owned);
                }
            }
        }
        job.source = open(name.c_str(), true);
        if (!job.source) { fail(entry); return false; }
        ++counts.sourcesOpened;
        bool beats = false;
        job.seconds = length(job.source, &beats);
        job.channels = channels(job.source);
        const double rate = sampleRate(job.source);
        if (beats || !std::isfinite(job.seconds) || job.seconds <= 0 || !std::isfinite(rate) ||
            rate <= 0 || job.channels < 1 || job.channels > 256) { fail(entry); return false; }
        job.points = static_cast<int>(std::clamp(std::ceil(rate * job.seconds), 1.0, double(kBins)));
        // Begin consults the native cache and its alternate-location settings.
        // A zero return means no construction loop is needed.
        job.building = build(job.source, 0) != 0;
        if (job.building) ++counts.builds;
        return true;
    }
    bool finish(Entry& entry) {
        const size_t block = size_t(job.channels) * job.points;
        std::vector<double> samples(2 * block, 0);
        const int result = read(job.source, job.points / job.seconds, 0.0, job.channels,
                                job.points, 0, samples.data());
        const int n = result & 0xfffff, mode = (result >> 20) & 15;
        // A rounding difference of one bucket at EOF is normal; a long blank
        // tail after a short read would misrepresent the rest of the material.
        if (n < std::max(1, job.points-1) || n > job.points || mode > 1) { fail(entry); return false; }
        Waveform wave;
        wave.bins.resize(job.points);
        wave.seconds = job.seconds;
        for (int i = 0; i < n; ++i) {
            auto& b = wave.bins[i];
            for (int c = 0; c < job.channels; ++c) {
                const size_t idx = size_t(i)*job.channels + c;
                const double hi = samples[idx], lo = mode == 1 ? hi : samples[block + idx];
                if (!std::isfinite(hi) || !std::isfinite(lo)) { fail(entry); return false; }
                b.high = std::max(b.high, static_cast<float>(std::max(hi,lo)));
                b.low = std::min(b.low, static_cast<float>(std::min(hi,lo)));
            }
        }
        wave.revision = ++sequence;
        entry.wave = std::move(wave);
        ++counts.completed;
        forgetSource();
        entry.staged.reset();
        return true;
    }
    void trim() {
        if (entries.size() <= kEntries) return;
        std::vector<std::pair<uint64_t, std::wstring>> old;
        for (auto& p : entries) if (!wanted.count(p.first)) old.emplace_back(p.second.use, p.first);
        const auto take = std::min(old.size(), entries.size() - kEntries + kEntries/8);
        std::partial_sort(old.begin(), old.begin() + take, old.end());
        for (size_t i = 0; i < take; ++i) entries.erase(old[i].second);
        counts.evictions += take;
    }
};

PeakCache::PeakCache() = default;
PeakCache::~PeakCache() { shutdown(); }
bool PeakCache::init(void* (*fn)(const char*)) {
    shutdown();
    if (!fn) return false;
    auto s = std::make_unique<Impl>();
    for(auto& slow:s->slowDrives) slow=false;
    for(auto& canceled:s->abandonScan) canceled=false;
    s->open = reinterpret_cast<decltype(s->open)>(fn("PCM_Source_CreateFromFileEx"));
    s->destroy = reinterpret_cast<decltype(s->destroy)>(fn("PCM_Source_Destroy"));
    s->length = reinterpret_cast<decltype(s->length)>(fn("GetMediaSourceLength"));
    s->channels = reinterpret_cast<decltype(s->channels)>(fn("GetMediaSourceNumChannels"));
    s->sampleRate = reinterpret_cast<decltype(s->sampleRate)>(fn("GetMediaSourceSampleRate"));
    s->build = reinterpret_cast<decltype(s->build)>(fn("PCM_Source_BuildPeaks"));
    s->read = reinterpret_cast<decltype(s->read)>(fn("PCM_Source_GetPeaks"));
    s->mediaExt = reinterpret_cast<decltype(s->mediaExt)>(fn("IsMediaExtension"));
    if (!(s->open && s->destroy && s->length && s->channels && s->sampleRate && s->build && s->read && s->mediaExt))
        return false;
    s->central = centralDirectory(fn,s->localPeakStore);
    try {
        for (unsigned lane=0; lane<s->io.size(); ++lane) s->io[lane] = std::thread(&Impl::worker,s.get(),lane);
    } catch (...) {
        { std::lock_guard<std::mutex> lock(s->mutex); s->quit=true; }
        s->ready.notify_all();
        for(auto& worker:s->io) if(worker.joinable()) worker.join();
        return false;
    }
    impl_ = std::move(s);
    return true;
}
void PeakCache::setWanted(const std::vector<std::wstring>& paths,bool rowsChanged) {
    if (!impl_) return;
    auto& s = *impl_;
    std::vector<std::wstring> view;
    std::unordered_set<std::wstring> live;
    for (const auto& path : paths) if (!path.empty() && live.insert(path).second) view.push_back(path);
    if (rowsChanged && view == s.visible) return;
    auto previous=std::move(s.visible);
    s.visible = std::move(view);
    s.wanted = std::move(live);
    if (rowsChanged) s.lastViewChange = Clock::now();
    // The host stops calling tick() when Details is closed/hidden.
    if (s.visible.empty()) s.forgetSource();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.ioWanted=s.wanted;
        for(size_t lane=0;lane<s.scanning.size();++lane) {
            if(!s.scanning[lane].empty() && !s.wanted.count(s.scanning[lane]) && !s.abandonScan[lane].exchange(true))
                CancelSynchronousIo(s.io[lane].native_handle());
        }
        if(!s.stagingPath.empty() && !s.wanted.count(s.stagingPath)) {
            s.slot->cancelled=true;
            CancelSynchronousIo(s.io[1].native_handle());
        }
        for(auto& lane:s.requests)
            for (auto it=lane.begin();it!=lane.end();) {
                if (s.wanted.count(it->path)) { ++it; continue; }
                auto e=s.entries.find(it->path);
                if(e!=s.entries.end() && e->second.ticket==it->ticket) e->second.ticket=0;
                it=lane.erase(it);
            }
        if (!rowsChanged && !preview_.empty()) {
            // Promote a row already waiting in either I/O lane, or submit it
            // immediately without waiting for the next list refresh.
            for(auto& lane:s.requests) {
                auto it=std::find_if(lane.begin(),lane.end(),[&](const Probe& p){return p.path==preview_;});
                if(it!=lane.end())std::rotate(lane.begin(),it,it+1);
            }
            s.probe(preview_,Clock::now(),true);
            s.ready.notify_all();
        }
    }
    for(const auto& path:previous) if(!s.wanted.count(path)) {
        auto e=s.entries.find(path);
        if(e!=s.entries.end()) e->second.staged.reset();
    }
    // Passing over uncached rows must not evict already decoded waveforms.
    for(const auto& p:s.visible)
        if(auto it=s.entries.find(p);it!=s.entries.end())it->second.use=++s.sequence;
}
bool PeakCache::tick() {
    if (!impl_) return false;
    auto& s = *impl_;
    const auto now = Clock::now();
    const bool settled = now - s.lastViewChange >= std::chrono::milliseconds(240);
    bool dirty = false;
    if (s.job.source && !s.wanted.count(s.job.path)) s.forgetSource();
    std::deque<Observed> observed;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        observed.swap(s.results);
        if (settled) {
            for (const auto& path : s.visible) s.probe(path,now,path==preview_);
        } else if (!preview_.empty()) {
            s.probe(preview_,now,true);
        }
        if (!s.requests[0].empty() || !s.requests[1].empty()) s.ready.notify_all();
    }
    for (auto& r : observed) {
        auto it = s.entries.find(r.request.path);
        if (it == s.entries.end() || it->second.ticket != r.request.ticket) continue;
        auto& e = it->second;
        e.ticket = 0;
        if(r.abandoned) { e.nextProbe={}; continue; }
        e.nextProbe = now + (r.source.size ? kRecheck : kRetry);
        e.local = r.local;
        e.waitForSlot = r.waitForSlot;
        if (r.waitForSlot) e.nextProbe=now+std::chrono::milliseconds(120);
        else if(!r.local && r.wave.bins.empty() && !r.staged && !r.request.hasData) {
            ++s.counts.stagingSkipped;
            e.nextProbe=now+kRetry;
        }
        if (!(r.source == e.stamp)) {
            if (s.job.source && s.job.path == r.request.path) s.forgetSource();
            dirty |= !e.wave.bins.empty() && s.wanted.count(r.request.path);
            e.wave = {}; e.stamp = r.source; e.nextAttempt = {};
            e.staged.reset();
        }
        if(r.staged && s.wanted.count(r.request.path)) {
            e.staged=std::move(r.staged);
            ++s.counts.stagedCopies;
        }
        if (!r.wave.bins.empty()) {
            r.wave.revision = ++s.sequence;
            e.wave = std::move(r.wave);
            ++s.counts.sidecarReads;
            ++s.counts.completed;
            dirty |= s.wanted.count(r.request.path) != 0;
        }
    }
    // The scroll delay applies only to rows. A preview can use the native
    // peak builder as soon as the worker has checked the file.
    auto pending=[&](const std::wstring& path){
        const auto& e=s.entries.at(path);
        return ((e.local && s.localPeakStore) || e.staged) && e.stamp.size &&
               e.wave.bins.empty() && e.nextAttempt<=now;
    };
    s.trim();
    if (!settled && (preview_.empty() || !pending(preview_))) return dirty;
    if (s.job.source && !preview_.empty() && s.job.path!=preview_ && pending(preview_))
        s.forgetSource();
    const auto deadline = Clock::now() + std::chrono::milliseconds(2);
    do {
        if (!s.job.source) {
            auto end=settled?s.visible.end():s.visible.begin()+1;
            auto p=std::find_if(s.visible.begin(),end,pending);
            if(p==end)break;
            if (!s.start(*p, s.entries.at(*p))) continue;
            if (Clock::now() >= deadline) break;
        }
        if (s.job.building) {
            if (s.build(s.job.source, 1)) continue;
            s.build(s.job.source, 2);
            s.job.building = false;
            if (Clock::now() >= deadline) break;
        }
        dirty |= s.finish(s.entries.at(s.job.path));
    } while (Clock::now() < deadline);
    return dirty;
}
const Waveform* PeakCache::find(const std::wstring& path) const {
    if (!impl_) return nullptr;
    auto it = impl_->entries.find(path);
    return it == impl_->entries.end() || it->second.wave.bins.empty() ? nullptr : &it->second.wave;
}
PeakCacheStats PeakCache::stats() const {
    if (!impl_) return {};
    auto s = impl_->counts;
    s.entries = impl_->entries.size();
    { std::lock_guard<std::mutex> lock(impl_->mutex); s.copying=!impl_->stagingPath.empty(); }
    return s;
}
void PeakCache::shutdown() {
    if (!impl_) return;
    auto& s = *impl_;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.quit = true;
        for(auto& flag:s.abandonScan) flag=true;
        for(auto& lane:s.requests) lane.clear();
    }
    s.ready.notify_all();
    for(auto& worker:s.io) {
        while (WaitForSingleObject(worker.native_handle(), 25) == WAIT_TIMEOUT)
            CancelSynchronousIo(worker.native_handle());
        worker.join();
    }
    s.forgetSource();
    impl_.reset();
}
} // namespace requiem
