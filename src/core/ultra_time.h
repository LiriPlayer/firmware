#pragma once
#include <time.h>
// Keep the PCF85063 on standard time year-round. The two cutovers are
// 02:00 CET on the last Sundays in March and October.
inline bool ultraSummer(const tm &t){
    if(t.tm_mon!=2 && t.tm_mon!=9) return t.tm_mon>2 && t.tm_mon<9;
    int sunday=31-(t.tm_wday+31-t.tm_mday)%7;
    bool after=t.tm_mday>sunday || (t.tm_mday==sunday && t.tm_hour>=2);
    return t.tm_mon==2?after:!after;
}
inline tm ultraLocal(tm t){
    if(bruceConfig.tmz==1 && ultraSummer(t)){++t.tm_hour;mktime(&t);}
    return t;
}
inline bool ultraStandard(tm &t,int h,int m){
    t.tm_hour=h;t.tm_min=m;t.tm_sec=0;
    mktime(&t);
    if(bruceConfig.tmz==1 && ultraSummer(t)){
        --t.tm_hour;mktime(&t);
        if(ultraLocal(t).tm_hour!=h)return false;
    }
    return true;
}
