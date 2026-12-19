#pragma once
#include <globals.h>
void ultraPublish(const std::vector<Option>&,const String&,int);
void ultraHideMenu();
inline int ultraDepth=0;
inline bool ultraChildBack=false;
bool ultraStopping();
bool ultraShowAlarm();
void ultraRequestHome();
void ultraToggleHome();
bool ultraToolAttentionActive();
// eigen Build 13: sessions behind the watch face (ultra_stop.inc)
void ultraFramePush(bool tool,const char *name);
void ultraFramePop();
void ultraFrameKeep();
uint32_t ultraToolInstance();
bool ultraToolRunning();
void ultraToolStatus(const char *s);
void ultraToolAttention();
bool ultraOverlayActive();
bool ultraOverlayBusy();
void ultraOverlayOpen();
void ultraOverlayEnd();
void ultraHoldProgress(int permille);
bool ultraRequestStop(uint32_t instance);
void ultraSessionInfo();
// eigen 13f: USB serial guard (ultra_stop.inc) and the 1 min dim time in apps
void ultraSerialGuardStart();
void ultraSerialTest(int seconds);
void ultraSerialReport();
void ultraSerialGuard(bool on);
bool ultraInApp();
void ultraStopHint();
// USB "nav hangtest" (test only): the timer loop stops seeing Esc, like a hung tool.
inline volatile bool ultraHangTest=false;
struct UltraFrameScope{
    UltraFrameScope(bool tool,const char *name){ultraFramePush(tool,name);}
    ~UltraFrameScope(){ultraFramePop();}
};
struct UltraSnapshot{
    String title;
    std::vector<String> labels;
    int active=-1;
    int type=0;
};
UltraSnapshot ultraSnapshot();
bool ultraChoose(int index,String &name);
