#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Metadata reader only. Nothing here configures a radio or interprets payloads.
namespace UltraSub {
constexpr size_t maxBytes = 256 * 1024;
struct Summary {
    uint32_t hz = 0;
    bool raw = false;
    char preset[65] = {}, protocol[49] = {};
};
inline bool number(const char *s, uint32_t &value) {
    value = 0;
    if (!*s) return false;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return false;
        unsigned digit = *s - '0';
        if (value > (UINT32_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    return value != 0;
}
inline const char *inspect(const uint8_t *bytes, size_t n, Summary &info) {
    info = Summary{};
    if (!bytes || !n || n > maxBytes) return "Dateigroesse";
    unsigned seen = 0;
    bool rawData = false, keyData = false;
    for (size_t i = 0; i < n;) {
        const size_t first = i;
        while (i < n && bytes[i] != '\n') ++i;
        size_t end = i;
        if (i < n) ++i;
        if (end > first && bytes[end-1] == '\r') --end;
        for (size_t k = first; k < end; ++k)
            if ((bytes[k] < 32 && bytes[k] != '\t') || bytes[k] == 127) return "Kein Text";
        if (end == first || bytes[first] == '#') continue;
        size_t sep = first;
        while (sep < end && bytes[sep] != ':') ++sep;
        if (sep == end || sep == first || sep-first > 48) return "Feld ungueltig";
        char field[49] = {};
        memcpy(field, bytes+first, sep-first);
        size_t v = sep+1;
        while (v < end && (bytes[v]==' ' || bytes[v]=='\t')) ++v;
        while (end > v && (bytes[end-1]==' ' || bytes[end-1]=='\t')) --end;
        // Even very long RAW rows stay in the original buffer.
        if (!strcmp(field,"RAW_Data")) { rawData |= end > v; continue; }
        if (!strcmp(field,"Key")) { keyData |= end > v; continue; }
        unsigned bit = !strcmp(field,"Filetype") ? 1 : !strcmp(field,"Version") ? 2 :
                       !strcmp(field,"Frequency") ? 4 : !strcmp(field,"Preset") ? 8 :
                       !strcmp(field,"Protocol") ? 16 : 0;
        if (!bit) continue;
        if (seen & bit) return "Doppeltes Feld";
        seen |= bit;
        if (end == v || end-v > 64) return "Feldlaenge";
        char val[65] = {};
        for (size_t k=v; k<end; ++k) {
            if (bytes[k] < 32 || bytes[k] > 126) return "Feldzeichen";
            val[k-v] = char(bytes[k]);
        }
        switch (bit) {
        case 1:
            info.raw = !strcmp(val,"Flipper SubGhz RAW File");
            if (!info.raw && strcmp(val,"Flipper SubGhz Key File")) return "Dateityp";
            break;
        case 2: if (strcmp(val,"1")) return "Version"; break;
        case 4: if (!number(val,info.hz)) return "Frequenz"; break;
        case 8: memcpy(info.preset,val,end-v+1); break;
        case 16:
            if (end-v >= sizeof(info.protocol)) return "Protokolllaenge";
            memcpy(info.protocol,val,end-v+1);
            break;
        }
    }
    if (seen != 31) return "Kopf unvollstaendig";
    if (info.raw != (strcmp(info.protocol,"RAW")==0)) return "Protokollkonflikt";
    if (info.raw ? (!rawData || keyData) : (!keyData || rawData)) return "Datenfeld fehlt/falsch";
    return nullptr;
}
}
