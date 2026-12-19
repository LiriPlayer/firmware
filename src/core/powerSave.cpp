#include "powerSave.h"
#include "display.h"
#include "settings.h"

/* Check if it's time to put the device to sleep */
#define SCREEN_OFF_DELAY 5000

void fadeOutScreen(int startValue) {
    for (int brightValue = startValue; brightValue >= 0; brightValue -= 1) {
        setBrightness(max(brightValue, 0), false);
        delay(5);
    }
    turnOffDisplay();
}

void checkPowerSaveTime() {
#if __has_include(<ultra_ui.h>)
    extern volatile bool ultraResting;
    if (ultraResting) return;
    // eigen Build 13: a running tool gets the dimmed face with its status,
    // never a dark screen (the tool keeps working behind the face).
    extern bool ultraToolRunning();
    extern void ultraRequestHome();
    extern bool ultraToolAttentionActive();
    extern bool ultraOverlayBusy();
    extern bool ultraInApp();
    extern bool ultraAwake();
    // eigen 13f: inside a tool or its own menus the screen stays bright
    // for at least 1 min; the watch face (also over a running tool) keeps the
    // normal time (20 s).
    const unsigned long appMs = 60000UL;
    unsigned long dimMs = (unsigned long)bruceConfig.dimmerSet * 1000UL;
    if (bruceConfig.dimmerSet != 0 && !ultraOverlayBusy() && ultraInApp() && dimMs < appMs) dimMs = appMs;
    if (ultraToolRunning()) {
        if (ultraAwake()) return;
        if (bruceConfig.dimmerSet == 0 || dimmer || isSleeping) return;
        if (millis() - previousMillis >= dimMs) {
            dimmer = true;
            // Dim, but keep a tool's own view (a firing alarm) in front: only
            // slide the watch face over the tool when nothing is demanding the screen.
            if (!ultraToolAttentionActive()) ultraRequestHome();
            setBrightness(min(8, int(bruceConfig.bright)), false);
        }
        return;
    }
#endif
    if (bruceConfig.dimmerSet == 0) return;

    unsigned long elapsed = millis() - previousMillis;
    int startDimmerBright = bruceConfig.bright / 3;
#if __has_include(<ultra_ui.h>)
    unsigned long dimmerSetMs = dimMs;
#else
    int dimmerSetMs = bruceConfig.dimmerSet * 1000;
#endif

    if (elapsed >= dimmerSetMs && !dimmer && !isSleeping) {
        dimmer = true;
        setBrightness(startDimmerBright, false);
    } else if (elapsed >= (dimmerSetMs + SCREEN_OFF_DELAY) && !isScreenOff && !isSleeping) {
        isScreenOff = true;
        fadeOutScreen(startDimmerBright);
    }
}

void sleepModeOn() {
    isSleeping = true;
    setCpuFrequencyMhz(80);

    int startDimmerBright = bruceConfig.bright / 3;

    fadeOutScreen(startDimmerBright);

    panelSleep(true); //  power down screen

    disableCore0WDT();
#if SOC_CPU_CORES_NUM > 1
    disableCore1WDT();
#endif
    disableLoopWDT();
    delay(200);
}

void sleepModeOff() {
    isSleeping = false;
    setCpuFrequencyMhz(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);

    panelSleep(false); // wake the screen back up

    getBrightness();
    enableCore0WDT();
#if SOC_CPU_CORES_NUM > 1
    enableCore1WDT();
#endif
    enableLoopWDT();
    feedLoopWDT();
    delay(200);
}
