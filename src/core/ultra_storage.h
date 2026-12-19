#pragma once
#include "sd_functions.h"
#include <mbedtls/sha256.h>

// Ultra only. LittleFS rename replaces the old file after a complete, verified write.
namespace UltraStorage {
static bool replace(const char *path,const uint8_t *bytes,size_t size){
    if(!bytes || !size || LittleFS.totalBytes()<LittleFS.usedBytes()+size+8192) return false;
    String tmp=String(path)+".new";
    File f=LittleFS.open(tmp,FILE_WRITE);
    if(!f) return false;
    bool ok=f.write(bytes,size)==size;
    f.close();
    File check=LittleFS.open(tmp,FILE_READ);
    ok=ok && check && check.size()==size;
    uint8_t buf[256];
    for(size_t i=0;ok && i<size;i+=sizeof(buf)){
        size_t n=size-i<sizeof(buf)?size-i:sizeof(buf);
        ok=check.read(buf,n)==n && !memcmp(buf,bytes+i,n);
    }
    check.close();
    if(ok && LittleFS.rename(tmp.c_str(),path)) return true;
    LittleFS.remove(tmp);
    return false;
}
template<class Doc> static void save(const char *path,const Doc &doc){
    String text;
    const size_t size=measureJsonPretty(doc);
    if(doc.overflowed() || size<5 || !text.reserve(size+1) ||
       serializeJsonPretty(doc,text)!=size || text.length()!=size ||
       !replace(path,reinterpret_cast<const uint8_t*>(text.c_str()),size))
        Serial.println("[UltraFS] save failed");
}
constexpr const char *liftPath="/UltraLift-fc8e1ce9.fw";
constexpr size_t liftSize=109252;
static bool readLift(fs::FS &source,uint8_t *p){
    if(!p || !source.exists(liftPath)) return false;
    File f=source.open(liftPath,FILE_READ);
    if(!f || f.size()!=liftSize) return false;
    const uint8_t sha[32]={0xfc,0x8e,0x1c,0xe9,0,0xc9,0x95,0x39,0x17,0xdd,0x65,0xa7,0xe6,0xb1,0x34,0x15,
        0x44,0x09,0xf1,0xfb,0x8f,0xb4,0x41,0x13,0x8a,0x46,0xc7,0xbe,0xf1,0x5f,0xb6,0xc3};
    uint8_t sum[32];
    return f.read(p,liftSize)==liftSize && !mbedtls_sha256(p,liftSize,sum,0) && !memcmp(sum,sha,32);
}
static void ensureLift(bool mounted){
    auto *p=static_cast<uint8_t*>(heap_caps_malloc(liftSize,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    bool ok=readLift(LittleFS,p);
    const bool local=ok;
    // Only the pinned Bosch image is eligible for import. Never import settings.
    if(!ok && mounted && readLift(SD,p))
        ok=replace(liftPath,p,liftSize) && readLift(LittleFS,p);
    free(p);
    Serial.printf("[UltraFS] config=internal lift=%s\n",local?"internal":ok?"copied+verified":"missing");
}
}
