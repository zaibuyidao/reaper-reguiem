#include "client.hpp"
#include "transport.hpp"
#include "json11.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace eleven {
namespace {
constexpr size_t maxAudio=32*1024*1024;
constexpr size_t maxList=8*1024*1024;
bool mp3(const std::string& body){
    // Skip an optional ID3v2 tag. Reject JSON/HTML and partial responses before writing.
    auto data=reinterpret_cast<const unsigned char*>(body.data());
    size_t i=0;
    if(body.size()>=10 && !body.compare(0,3,"ID3")){
        for(int j=6;j<10;++j){
            if(data[j]&128)return false;
            i=i*128+data[j];
        }
        i+=10;
    }
    if(i+4>body.size() || data[i]!=255 || (data[i+1]&254)!=250 || (data[i+2]&12))return false;
    constexpr int rates[]={0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
    int rate=rates[data[i+2]>>4];
    return rate && i+144000*rate/44100+((data[i+2]>>1)&1)<=body.size();
}
std::string filename(){
    using namespace std::chrono;
    auto now=system_clock::now();
    auto stamp=system_clock::to_time_t(time_point_cast<seconds>(now));
    std::tm time{};
#ifdef _WIN32
    localtime_s(&time,&stamp);
#else
    localtime_r(&stamp,&time);
#endif
    std::ostringstream name;
    name<<"EL-"<<std::put_time(&time,"%Y%m%d-%H%M%S")<<"-"<<std::setfill('0')
        <<std::setw(6)<<duration_cast<microseconds>(now.time_since_epoch()).count()%1000000<<".mp3";
    return name.str();
}
}
translation::Response send(const char* path,const std::string& key,const std::string& json,Cancel stop){
    std::string url="https://api.elevenlabs.io";
    url+=path;
    return translation::sendRequest(url.c_str(),key,json,stop,json.empty()?20:120,
                                    json.empty()?maxList:maxAudio,translation::Auth::xiKey);
}
bool validId(const std::string& s){
    return !s.empty() && s.size()<=256 &&
        s.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_-")==s.npos;
}
std::string failure(int code){
    switch(code){
        case 0:return "ElevenLabs request failed. Check the network and system curl.";
        case 401:case 403:return "Check the ElevenLabs key, permissions and remaining credits.";
        case 402:case 429:return "ElevenLabs quota or rate limit reached.";
        case 404:return "Resource unavailable. Refresh voices or check access.";
        case 400:case 422:return "ElevenLabs rejected the text or settings. Check length and options.";
        default:return "ElevenLabs error (HTTP "+std::to_string(code)+").";
    }
}
std::string connectionError(const std::string& key,Cancel stop,Send transport){
    if(stop)return {};
    if(key.empty())return "Enter an ElevenLabs API key first.";
    if(!validId(key))return "Check the ElevenLabs API key format.";
    // A read-only request uses the same permission as the voice picker.
    auto reply=transport("/v2/voices?page_size=1&include_total_count=false",key,{},stop);
    if(stop)return {};
    std::string error;
    auto json=json11::Json::parse(reply.body,error);
    if(reply.status==401 || reply.status==403){
        const auto& detail=json["detail"];
        if(detail["status"].string_value()=="missing_permissions" ||
           detail["code"].string_value()=="missing_permissions")
            return "ElevenLabs connected. This test requires Voices Read access.";
        if(reply.status==403)return "ElevenLabs denied access. Check permissions and IP restrictions.";
        return "ElevenLabs authentication failed. Check the key and Voices Read access.";
    }
    if(reply.status!=200)return failure(reply.status);
    if(!error.empty() || !json["voices"].is_array())return "Unexpected ElevenLabs response.";
    return {};
}
Result render(const Request& r,const std::string& endpoint,const std::string& body,Cancel stop,Send transport){
    if(stop)return {};
    if(!validId(r.key))return Result::fail("Check the ElevenLabs API key in AI settings.");
    if(r.text.find_first_not_of(" \t\r\n")==r.text.npos || body.size()>27000)
        return Result::fail("Enter a shorter, non-empty description or script.");
    std::error_code ec;
    if(r.directory.empty() || (!fs::create_directories(r.directory,ec) && ec))
        return Result::fail("Cannot create the Requiem audio directory.");
    auto file=r.directory/filename();
    auto temp=file;
    temp+=".part";
    // Check writability before starting a billable operation.
    if(fs::exists(file,ec) || fs::exists(temp,ec))return Result::fail("File already exists. Try again.");
    struct Cleanup {
        fs::path path;
        ~Cleanup(){std::error_code ignored;fs::remove(path,ignored);}
    } cleanup{temp};
    std::ofstream out(temp,std::ios::binary);
    if(!out)return Result::fail("Cannot write to the Requiem audio directory.");
    auto url=endpoint+"?output_format=mp3_44100_128";
    auto reply=transport(url.c_str(),r.key,body,stop);
    if(stop)return {};
    if(reply.status!=200)return Result::fail(failure(reply.status));
    if(!mp3(reply.body))return Result::fail("ElevenLabs returned invalid MP3 audio.");
    out.write(reply.body.data(),std::streamsize(reply.body.size()));
    out.close();
    if(!out)return Result::fail("Could not write generated audio. Check free space.");
    if(stop)return {};
    fs::rename(temp,file,ec);
    if(ec)return Result::fail("Cannot save the generated MP3.");
    Result result;
    result.file=std::move(file);
    return result;
}
std::vector<fs::path> history(const fs::path& dir){
    std::vector<fs::path> files;
    std::error_code ec;
    if(dir.empty())return files;
    for(fs::directory_iterator i(dir,ec),end;!ec && i!=end;i.increment(ec)){
        auto path=i->path();
        if(path.extension()==".mp3" && path.filename().u8string().find("EL-")==0 &&
           fs::is_regular_file(i->symlink_status(ec)))files.push_back(path);
    }
    std::sort(files.begin(),files.end());
    if(files.size()>50)files.erase(files.begin(),files.end()-50);
    return files;
}
}
