#include "pcf85063_RTC.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <Arduino.h>

// eigen 13b: several tasks read the clock (loop task status bar, overlay
// painter). Without a lock the register pointer, the read and the shared
// Wire receive buffer interleave and give a wrong time (seen: 21:50 for 18:53).
static SemaphoreHandle_t rtcMutex() {
    static SemaphoreHandle_t m = xSemaphoreCreateRecursiveMutex();
    return m;
}
struct RtcLock {
    RtcLock() { xSemaphoreTakeRecursive(rtcMutex(), portMAX_DELAY); }
    ~RtcLock() { xSemaphoreGiveRecursive(rtcMutex()); }
};

#ifndef RTC_SDA
#define RTC_SDA 21
#endif
#ifndef RTC_SCL
#define RTC_SCL 22
#endif

void pcf85063_RTC::begin(void) {
    wr->begin(RTC_SDA, RTC_SCL);

    // Initialize PCF85063 with basic settings
    // Reset oscillator stop flag and enable normal operation
    uint8_t ctrl1 = ReadReg(PCF85063_REG_CTRL1);
    ctrl1 &= ~0x20; // Clear OSF (Oscillator Stop Flag)
    WriteReg(PCF85063_REG_CTRL1, ctrl1);
}

void pcf85063_RTC::GetPcf85063Time(void) {
    RtcLock l;
    wr->beginTransmission(PCF85063_ADDR);
    wr->write(PCF85063_REG_SC);
    wr->endTransmission();
    wr->requestFrom(PCF85063_ADDR, 7);

    while (wr->available()) {
        trdata[0] = wr->read(); // Seconds
        trdata[1] = wr->read(); // Minutes
        trdata[2] = wr->read(); // Hours
        trdata[3] = wr->read(); // Day of month
        trdata[4] = wr->read(); // Day of week
        trdata[5] = wr->read(); // Month
        trdata[6] = wr->read(); // Year
    }

    DataMask();
    Bcd2asc();
    Str2Time();
}

void pcf85063_RTC::Str2Time(void) {
    Second = (asc[0] - 0x30) * 10 + asc[1] - 0x30;
    Minute = (asc[2] - 0x30) * 10 + asc[3] - 0x30;
    Hour = (asc[4] - 0x30) * 10 + asc[5] - 0x30;
}

void pcf85063_RTC::DataMask() {
    trdata[0] = trdata[0] & 0x7F; // Seconds (bit 7 is OS - Oscillator Stop)
    trdata[1] = trdata[1] & 0x7F; // Minutes (bit 7 unused)
    trdata[2] = trdata[2] & 0x3F; // Hours (bits 7-6 unused)
    trdata[3] = trdata[3] & 0x3F; // Day of month (bits 7-6 unused)
    trdata[4] = trdata[4] & 0x07; // Day of week (bits 7-3 unused)
    trdata[5] = trdata[5] & 0x1F; // Month (bits 7-5 unused)
    trdata[6] = trdata[6] & 0xFF; // Year (all bits used)
}

void pcf85063_RTC::Bcd2asc(void) {
    uint8_t i, j;
    for (j = 0, i = 0; i < 7; i++) {
        asc[j++] = (trdata[i] & 0xF0) >> 4 | 0x30;
        asc[j++] = (trdata[i] & 0x0F) | 0x30;
    }
}

uint8_t pcf85063_RTC::Bcd2ToByte(uint8_t Value) {
    uint8_t tmp = 0;
    tmp = ((uint8_t)(Value & (uint8_t)0xF0) >> (uint8_t)0x4) * 10;
    return (tmp + (Value & (uint8_t)0x0F));
}

uint8_t pcf85063_RTC::ByteToBcd2(uint8_t Value) {
    uint8_t bcdhigh = 0;

    while (Value >= 10) {
        bcdhigh++;
        Value -= 10;
    }

    return ((uint8_t)(bcdhigh << 4) | Value);
}

bool pcf85063_RTC::readRegs(uint8_t reg, uint8_t *buf, uint8_t n) {
    RtcLock l;
    wr->beginTransmission(PCF85063_ADDR);
    wr->write(reg);
    if (wr->endTransmission(false) != 0) return false; // keeps the bus for the read
    if (wr->requestFrom(PCF85063_ADDR, n) != n) return false;
    for (uint8_t i = 0; i < n; i++) {
        int v = wr->read();
        if (v < 0) return false;
        buf[i] = (uint8_t)v;
    }
    return true;
}

static bool bcdOk(uint8_t v) { return (v & 0x0F) <= 9 && (v >> 4) <= 9; }

// Seconds..year in one burst: the chip latches all registers, so time and
// date belong together (no mix at midnight). Invalid data -> false.
bool pcf85063_RTC::readClock(RTC_TimeTypeDef *t, RTC_DateTypeDef *d) {
    uint8_t b[7];
    for (int attempt = 0; attempt < 3; attempt++) {
        if (!readRegs(PCF85063_REG_SC, b, 7)) continue;
        const uint8_t sc = b[0] & 0x7F, mn = b[1] & 0x7F, hr = b[2] & 0x3F, dm = b[3] & 0x3F,
                      wd = b[4] & 0x07, mo = b[5] & 0x1F, yr = b[6];
        if (!bcdOk(sc) || !bcdOk(mn) || !bcdOk(hr) || !bcdOk(dm) || !bcdOk(mo) || !bcdOk(yr)) continue;
        const uint8_t S = Bcd2ToByte(sc), M = Bcd2ToByte(mn), H = Bcd2ToByte(hr), D = Bcd2ToByte(dm),
                      MO = Bcd2ToByte(mo);
        if (S > 59 || M > 59 || H > 23 || D < 1 || D > 31 || MO < 1 || MO > 12) continue;
        if (t) { t->Seconds = S; t->Minutes = M; t->Hours = H; }
        if (d) { d->Date = D; d->WeekDay = wd; d->Month = MO; d->Year = 2000 + Bcd2ToByte(yr); }
        return true;
    }
    return false;
}

void pcf85063_RTC::GetTime(RTC_TimeTypeDef *RTC_TimeStruct) {
    static RTC_TimeTypeDef last = {0, 0, 0};
    RtcLock l;
    if (readClock(&last, nullptr)) {}
    *RTC_TimeStruct = last; // on a failed read keep the last good value
}

void pcf85063_RTC::SetTime(RTC_TimeTypeDef *RTC_TimeStruct) {
    RtcLock l;
    if (RTC_TimeStruct == NULL) return;

    // Stop the clock to ensure atomic update
    uint8_t ctrl1 = ReadReg(PCF85063_REG_CTRL1);
    WriteReg(PCF85063_REG_CTRL1, ctrl1 | 0x20); // Set STOP bit

    wr->beginTransmission(PCF85063_ADDR);
    wr->write(PCF85063_REG_SC);
    wr->write(ByteToBcd2(RTC_TimeStruct->Seconds) & 0x7F); // Clear OS bit
    wr->write(ByteToBcd2(RTC_TimeStruct->Minutes));
    wr->write(ByteToBcd2(RTC_TimeStruct->Hours));
    wr->endTransmission();

    // Restart the clock
    WriteReg(PCF85063_REG_CTRL1, ctrl1 & 0xDF); // Clear STOP bit
}

void pcf85063_RTC::GetDate(RTC_DateTypeDef *RTC_DateStruct) {
    static RTC_DateTypeDef last = {0, 1, 1, 2000};
    RtcLock l;
    if (readClock(nullptr, &last)) {}
    *RTC_DateStruct = last;
}

void pcf85063_RTC::SetDate(RTC_DateTypeDef *RTC_DateStruct) {
    RtcLock l;
    if (RTC_DateStruct == NULL) return;

    // Stop the clock to ensure atomic update
    uint8_t ctrl1 = ReadReg(PCF85063_REG_CTRL1);
    WriteReg(PCF85063_REG_CTRL1, ctrl1 | 0x20); // Set STOP bit

    wr->beginTransmission(PCF85063_ADDR);
    wr->write(PCF85063_REG_DM);
    wr->write(ByteToBcd2(RTC_DateStruct->Date));
    wr->write(ByteToBcd2(RTC_DateStruct->WeekDay));
    wr->write(ByteToBcd2(RTC_DateStruct->Month));
    wr->write(ByteToBcd2((uint8_t)(RTC_DateStruct->Year % 100))); // PCF85063 year is 00-99
    wr->endTransmission();

    // Restart the clock
    WriteReg(PCF85063_REG_CTRL1, ctrl1 & 0xDF); // Clear STOP bit
}

void pcf85063_RTC::WriteReg(uint8_t reg, uint8_t data) {
    RtcLock l;
    wr->beginTransmission(PCF85063_ADDR);
    wr->write(reg);
    wr->write(data);
    wr->endTransmission();
}

uint8_t pcf85063_RTC::ReadReg(uint8_t reg) {
    RtcLock l;
    wr->beginTransmission(PCF85063_ADDR);
    wr->write(reg);
    wr->endTransmission(false);
    wr->requestFrom(PCF85063_ADDR, 1);
    return wr->read();
}

int pcf85063_RTC::SetAlarmIRQ(int afterSeconds) {
    // Clear any existing alarm interrupt
    uint8_t ctrl2 = ReadReg(PCF85063_REG_CTRL2);

    if (afterSeconds < 0) {
        // Disable alarm
        ctrl2 &= ~0x80; // Clear AIE (Alarm Interrupt Enable)
        WriteReg(PCF85063_REG_CTRL2, ctrl2);
        return -1;
    }

    // PCF85063 timer setup - use countdown timer for alarm functionality
    // Timer can count seconds (0-255) or minutes (0-255)
    uint8_t timer_mode;
    uint8_t timer_value;

    if (afterSeconds > 255) {
        // Use minute timer
        timer_value = (afterSeconds / 60) & 0xFF;
        timer_mode = 0x92; // Timer enabled, source clock = 1/60 Hz, interrupt enabled
        afterSeconds = timer_value * 60;
    } else {
        // Use second timer
        timer_value = afterSeconds & 0xFF;
        timer_mode = 0x91; // Timer enabled, source clock = 1 Hz, interrupt enabled
    }

    WriteReg(PCF85063_REG_TIMER_VALUE, timer_value);
    WriteReg(PCF85063_REG_TIMER_MODE, timer_mode);

    // Enable timer interrupt
    ctrl2 |= 0x01; // Set TIE (Timer Interrupt Enable)
    WriteReg(PCF85063_REG_CTRL2, ctrl2);

    return afterSeconds;
}

void pcf85063_RTC::clearIRQ() {
    uint8_t ctrl2 = ReadReg(PCF85063_REG_CTRL2);
    ctrl2 &= 0x7D; // Clear TF and AF flags
    WriteReg(PCF85063_REG_CTRL2, ctrl2);
}

void pcf85063_RTC::disableIRQ() {
    clearIRQ();
    uint8_t ctrl2 = ReadReg(PCF85063_REG_CTRL2);
    ctrl2 &= 0x7E; // Clear TIE and AIE
    WriteReg(PCF85063_REG_CTRL2, ctrl2);
}

// PCF85063 specific functions
void pcf85063_RTC::setClockOutput(uint8_t frequency) {
    uint8_t ctrl2 = ReadReg(PCF85063_REG_CTRL2);
    ctrl2 &= 0xF8; // Clear COF bits
    ctrl2 |= (frequency & 0x07);
    WriteReg(PCF85063_REG_CTRL2, ctrl2);
}

void pcf85063_RTC::setBatteryLowDetection(bool enable) {
    uint8_t ctrl1 = ReadReg(PCF85063_REG_CTRL1);
    if (enable) {
        ctrl1 |= 0x04; // Set BLF bit
    } else {
        ctrl1 &= 0xFB; // Clear BLF bit
    }
    WriteReg(PCF85063_REG_CTRL1, ctrl1);
}

void pcf85063_RTC::reset() {
    // Software reset - clear all registers to default values
    WriteReg(PCF85063_REG_CTRL1, 0x58); // Default value with software reset
    delay(10);                          // Give time for reset
}

struct tm pcf85063_RTC::getTimeStruct() {
    // One consistent snapshot; a failed read returns the last good one.
    static struct tm last = {0};
    RTC_TimeTypeDef t;
    RTC_DateTypeDef d;
    if (readClock(&t, &d)) {
        struct tm timeinfo = {0};
        timeinfo.tm_sec = t.Seconds;
        timeinfo.tm_min = t.Minutes;
        timeinfo.tm_hour = t.Hours;
        timeinfo.tm_mday = d.Date;
        timeinfo.tm_mon = d.Month - 1;
        timeinfo.tm_year = d.Year - 1900;
        timeinfo.tm_wday = d.WeekDay;
        mktime(&timeinfo); // normalizes and sets tm_yday
        RtcLock l;
        last = timeinfo;
        return timeinfo;
    }
    RtcLock l;
    Serial.println("[RTC] read failed, last value kept");
    return last;
}
