#include <Wire.h>
#include "ultra_storage.h"
#include <atomic>
#include <mbedtls/sha256.h>
#include <bosch/bhi260x/bhy2.h>

extern bool ultraLiftPower(bool);
namespace Raise {
static std::atomic<bool> enabled{false};
enum Phase { Idle, Loading, Ready, Fault };
static std::atomic<int> phase{Idle};
static bhy2_dev dev{};
static uint8_t address=0x28, channel=BHY2_SENSOR_ID_ACC;
static uint8_t fifo[768];
// checkAndRecoverSysI2CBus samples the same pins under inputLock.
// Release between transactions to service touch throughout the transfer.
struct Transfer {
    Transfer(){inputLock();}
    ~Transfer(){inputUnlock();}
};
static int8_t readReg(uint8_t reg,uint8_t *p,uint32_t n,void*) {
    Transfer guard;
    if (!enabled) return -1;
    Wire.beginTransmission(address);
    Wire.write(reg);
    if(Wire.endTransmission(false)!=0 || Wire.requestFrom(address,size_t(n),true)!=n) return -1;
    for(uint32_t i=0;i<n;i++) p[i]=Wire.read();
    return 0;
}
static int8_t writeReg(uint8_t reg,const uint8_t *p,uint32_t n,void*) {
    Transfer guard;
    if (!enabled) return -1;
    Wire.beginTransmission(address);
    Wire.write(reg);
    size_t written=Wire.write(p,n);
    return Wire.endTransmission()==0 && written==n ? 0 : -1;
}
static void waitUs(uint32_t n,void*) {
    if(n>=2000) delay((n+999)/1000); else delayMicroseconds(n);
}
// Arm only after the wrist has left the viewing position. Three consecutive
// samples in the new pose reject transient jolts and a stationary watch.
struct Gesture {
    int side=0,view=0;
    bool armed=false;
    bool sample(int x,int y,int z) {
        float zz=float(z)*z, total=float(x)*x+float(y)*y+zz;
        if(total<10000) {side=view=0;return false;}
        if(zz<0.22f*total) {
            if(side<4 && ++side==4) armed=true;
        } else side=0;
        if(!armed || zz<0.46f*total) {view=0;return false;}
        if(++view<3) return false;
        armed=false; view=0;
        return true;
    }
};
static Gesture gesture;
static bool triggered=false;
static uint32_t samples=0;
static void data(const bhy2_fifo_parse_data_info *f,void*) {
    if(f->data_size<6) return;
    const auto *p=f->data_ptr;
    int x=BHY2_LE2S16(p),y=BHY2_LE2S16(p+2),z=BHY2_LE2S16(p+4);
    if(++samples==1) Serial.printf("[Lift] xyz %d %d %d\n",x,y,z);
    if(gesture.sample(x,y,z)) triggered=true;
}
static int poll() {return bhy2_get_and_process_fifo(fifo,sizeof(fifo),&dev);}
static bool rate(bool on) {return !bhy2_set_virt_sensor_cfg(channel,on?25.0f:0.0f,0,&dev);}
static bool boot(uint8_t *fw) {
    uint8_t chip=0;
    if(bhy2_init(BHY2_I2C_INTERFACE,readReg,writeReg,waitUs,64,&address,&dev)) return false;
    if(bhy2_get_chip_id(&chip,&dev) || chip!=BHI260_CHIP_ID) {
        address=0x29;
        if(bhy2_get_chip_id(&chip,&dev) || chip!=BHI260_CHIP_ID) return false;
    }
    Serial.printf("[Lift] BHI260 %02x\n",address);
    if(bhy2_soft_reset(&dev) || bhy2_set_host_interrupt_ctrl(BHY2_ICTL_DISABLE_DEBUG,&dev)
        || bhy2_set_host_intf_ctrl(BHY2_HIF_CTRL_ASYNC_STATUS_CHANNEL,&dev)) return false;
    int r=bhy2_upload_firmware_to_ram(fw,109252,nullptr,nullptr,&dev);
    if(!r) { Serial.println("[Lift] uploaded"); r=bhy2_boot_from_ram(&dev); }
    if(!r) { Serial.println("[Lift] booted"); r=poll(); }
    if(!r) { Serial.println("[Lift] FIFO"); r=bhy2_update_virtual_sensor_list(&dev); }
    if(r) {Serial.printf("[Lift] boot error %d\n",r);return false;}
    if(!bhy2_is_sensor_available(channel,&dev)) channel=BHY2_SENSOR_ID_ACC_RAW;
    if(!bhy2_is_sensor_available(channel,&dev) ||
       bhy2_register_fifo_parse_callback(channel,data,nullptr,&dev) || !rate(true)) return false;
    for(int n=0;n<15 && samples<4;n++){delay(80);if(poll()) break;}
    return rate(false) && samples>=4;
}
static void load(void *p) {
    address=0x28;
    channel=BHY2_SENSOR_ID_ACC;
    samples=0;
    bool ok=enabled && ultraLiftPower(true);
    if(ok) {delay(100);ok=enabled && boot(static_cast<uint8_t*>(p));}
    free(p);
    Serial.printf("[Lift] sensor %s (%lu samples)\n",ok?"ready":"unavailable",(unsigned long)samples);
    {
        Transfer guard;
        if(!ok || !enabled) ultraLiftPower(false);
        phase.store(!enabled ? Idle : ok ? Ready : Fault);
    }
    vTaskDelete(nullptr);
}
static void start() {
    if(!enabled || phase.load()!=Idle) return;
    phase.store(Fault);
    auto *p=static_cast<uint8_t*>(heap_caps_malloc(UltraStorage::liftSize,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    bool valid=UltraStorage::readLift(LittleFS,p);
    if(valid) {
        phase.store(Loading);
        if(xTaskCreate(load,"wrist",6144,p,1,nullptr)==pdPASS) return;
    }
    free(p);
    phase.store(Fault);
    Serial.println("[Lift] file or memory error");
}
static void setEnabled(bool desired) {
    {
        Transfer guard;
        enabled.store(desired);
        if (phase.load() == Loading) return; // loader owns the rail until its final transaction
        if (!desired && !ultraLiftPower(false)) displayError("Sensor Power",false);
        phase.store(Idle);
    }
    if(desired) start();
}
static bool begin() {
    if(!enabled || phase.load()!=Ready) return false;
    poll();
    gesture={}; triggered=false;
    samples=0;
    return rate(true);
}
} // namespace Raise
