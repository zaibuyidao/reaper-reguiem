#include "credentials.hpp"
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#elif defined(__APPLE__)
#include <Security/Security.h>
#include <cstring>
#endif

namespace translation {
namespace {
constexpr size_t providers=std::size(services);
const char* environment(size_t p){
#ifdef REQUIEM_ENABLE_ELEVENLABS
    if(p==providers)return "ELEVENLABS_API_KEY";
#endif
    return services[p].environment;
}
#ifdef _WIN32
std::wstring account(size_t p){
    std::string name=environment(p);
    return L"Requiem/SearchTranslation/"+std::wstring(name.begin(),name.end());
}
#elif defined(__APPLE__)
constexpr char service[]="Requiem.SearchTranslation";
#else
// Don't write keys into a portable REAPER profile or require a keyring daemon.
std::string sessionKeys[providers+1];
#endif
std::string readCredential(size_t p){
    auto variable=environment(p);
#ifdef _WIN32
    PCREDENTIALW cred{};
    if(CredReadW(account(p).c_str(),CRED_TYPE_GENERIC,0,&cred)){
        std::string key(reinterpret_cast<char*>(cred->CredentialBlob),cred->CredentialBlobSize);
        CredFree(cred);
        return key;
    }
#elif defined(__APPLE__)
    void* data{};
    UInt32 length{};
    if(SecKeychainFindGenericPassword(nullptr,sizeof(service)-1,service,UInt32(strlen(variable)),variable,
                                      &length,&data,nullptr)==errSecSuccess){
        std::string key(static_cast<char*>(data),length);
        SecKeychainItemFreeContent(nullptr,data);
        return key;
    }
#else
    if(!sessionKeys[size_t(p)].empty())return sessionKeys[size_t(p)];
#endif
#ifdef _WIN32
    char value[4096]{};
    auto n=GetEnvironmentVariableA(variable,value,sizeof(value));
    return n<sizeof(value)?value:"";
#else
    auto value=std::getenv(variable);
    return value?value:"";
#endif
}

bool storeCredential(size_t p,const std::string& key){
#ifdef _WIN32
    auto name=account(p);
    if(key.empty())return CredDeleteW(name.c_str(),CRED_TYPE_GENERIC,0) || GetLastError()==ERROR_NOT_FOUND;
    CREDENTIALW cred{};
    cred.Type=CRED_TYPE_GENERIC;
    cred.TargetName=name.data();
    cred.CredentialBlobSize=DWORD(key.size());
    cred.CredentialBlob=reinterpret_cast<BYTE*>(const_cast<char*>(key.data()));
    cred.Persist=CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&cred,0)!=FALSE;
#elif defined(__APPLE__)
    auto variable=environment(p);
    SecKeychainItemRef item{};
    auto status=SecKeychainFindGenericPassword(nullptr,sizeof(service)-1,service,UInt32(strlen(variable)),variable,
                                               nullptr,nullptr,&item);
    if(status==errSecItemNotFound)
        return key.empty() || SecKeychainAddGenericPassword(nullptr,sizeof(service)-1,service,UInt32(strlen(variable)),
            variable,UInt32(key.size()),key.data(),nullptr)==errSecSuccess;
    if(status!=errSecSuccess)return false;
    status=key.empty()?SecKeychainItemDelete(item):
        SecKeychainItemModifyAttributesAndData(item,nullptr,UInt32(key.size()),key.data());
    CFRelease(item);
    return status==errSecSuccess;
#else
    sessionKeys[size_t(p)]=key;
    return true;
#endif
}
}
std::string readKey(Provider p){return readCredential(size_t(p));}
bool storeKey(Provider p,const std::string& key){return storeCredential(size_t(p),key);}
#ifdef REQUIEM_ENABLE_ELEVENLABS
std::string elevenKey(){return readCredential(providers);}
bool storeElevenKey(const std::string& key){return storeCredential(providers,key);}
#endif
}
