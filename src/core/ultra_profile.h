#pragma once
// Ultra profile 1. The same 23 bytes are carried over LoRa and stored in a .twp.
namespace UltraPacket {
constexpr size_t bytes=23;
constexpr uint32_t windowMs=30000;

static uint16_t crc16(const uint8_t *data,size_t len){
    uint16_t crc=0xffff;
    for(size_t i=0;i<len;++i){
        crc^=uint16_t(data[i])<<8;
        for(int bit=0;bit<8;++bit) crc=(crc<<1)^((crc&0x8000)?0x1021:0);
    }
    return crc;
}
static const char *validate(const uint8_t *data,size_t len){
    if(!data || len!=bytes || data[6]!=14) return "Paketlaenge falsch";
    if(memcmp(data,"TW14",4) || data[4]!=1 || data[5]!=1) return "Falsches Profil";
    if(crc16(data,21)!=uint16_t(data[21]*256+data[22])) return "CRC falsch";
    if(memcmp(data+7,"T-WATCH-TEST",12)) return "Kein Testpaket";
    return nullptr;
}
static ConfigLoRa_t profile(){
    ConfigLoRa_t cfg;
    cfg.frequency=868.3f; cfg.bandwidth=125.0f; cfg.spreadingFactor=9;
    cfg.codingRate=7; cfg.syncWord=0x12; cfg.preambleLength=8;
    cfg.power=-9;
    return cfg;
}
}
