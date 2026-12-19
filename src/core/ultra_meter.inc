// Receive-only SX1262 level meter. The Ultra runs one foreground tool at a time.
#include "core/bus_HAL.h"
#include <RadioLib.h>
#include <atomic>
#include "ultra_profile.h"
extern bool prepareBoardLoRaRadio();
extern bool ultraSelectAntenna(bool usb);
extern int getLoraBusyPin();
extern int getLoraIrqPin();
extern SX1262 *lora1262;
extern SX1276 *lora1276;

// 14g2: tap latch from boards/lilygo-t-watch-ultra/interface.cpp (global scope).
extern volatile uint32_t ultraTapSeq;
extern volatile int ultraTapX,ultraTapY;
namespace UltraMeter {
constexpr uint32_t period=100, duration=120000;
constexpr int columns=121;
struct Channel { float mhz; const char *label; };
static constexpr Channel channels[]={{868.1f,"868,1"},{868.3f,"868,3"},{868.5f,"868,5"}};
constexpr uint16_t mint=0x7739, orange=0xfcaa, slate=0x10e5, sea=0x1145, muted=0xa598;
constexpr uint16_t white=0xffff, grid=0x29e8;

// Half-dB magnitudes straight from GetRssiInst. Zero marks a missing sample.
struct Trace {
    uint8_t values[columns]={},kinds[columns]={};
    uint8_t peak=255;
    int head=0;
    uint32_t epoch=0, bucket=0;
    void add(uint32_t now,uint8_t raw,uint8_t kind=0){
        if(!values[head]) epoch=now;
        const uint32_t slot=(now-epoch)/period;
        if(slot-bucket>=columns){
            memset(values,0,sizeof(values));memset(kinds,0,sizeof(kinds));
            bucket=slot;
        }
        while(bucket<slot){
            head=(head+1)%columns;
            values[head]=0;kinds[head]=0;
            ++bucket;
        }
        values[head]=raw;kinds[head]=kind;
        if(raw<peak) peak=raw;
    }
    uint8_t kindAt(int age) const {return kinds[(head+columns-age)%columns];}
    uint8_t eventAt(int age) const {return kindAt(age)&127;}
    int at(int age) const {return values[(head+columns-age)%columns];}
};
#include "ultra_record.inc"
struct Focus {
    uint32_t since=0;
    int raw=0,age=0;
    uint8_t kind=0;
    bool active() const {return raw && millis()-since<5000;}
    void select(const Trace &t,int index){
        int best=-1;
        for(int i=max(0,index-5);i<=min(columns-1,index+5);++i){
            if(!t.at(i))continue;
            if(best<0 || t.at(i)<t.at(best) ||
               (t.at(i)==t.at(best) && abs(i-index)<abs(best-index)))best=i;
        }
        if(t.at(index) && t.eventAt(index))best=index;
        raw=best<0?0:t.at(best);
        if(!raw)return;
        age=best;kind=t.kindAt(best);since=millis();
        Serial.printf("[LiveSD] detail age=%d raw=%d type=%d\n",age,raw,kind);
    }
};
struct View {
    Focus focus;
    int mode=0;
    bool fsk=false;
    bool recording=false,history=false,partial=false;
    uint32_t page=0,pages=0;
    int count=columns,pre=0;
    int startSec=-1;
    const char *note=nullptr;
};
struct Layout {
    int w,h;
    int step() const {return (w-68+9)/3;}
    int left(int i) const {return 34+i*step();}
    int top() const {return h-121;}
    int hit(int x,int y) const {
        if(y>=top() && y<top()+63)
            for(int i=0;i<3;i++) if(x>=left(i) && x<left(i)+step()-9) return i;
        return -1;
    }
};

static bool antennaHit(int x,int y){
    return x>=int(tftWidth)-148 && x<int(tftWidth)-34 && y>=15 && y<63;
}
static void header(const char *title,const char *timer,bool usb){
    const int x=int(tftWidth)-148;
    ultraText(title,118,39,164,mint,0);
    ultraText(timer,(194+x)/2,39,66,muted,0);
    const uint16_t color=usb?orange:mint;
    tft.fillRoundRect(x,15,114,48,18,sea);
    tft.drawRoundRect(x,15,114,48,18,color);
    for(int i=0;i<2;i++){
        tft.drawFastVLine(x+19+i,32,17,color);
        tft.drawLine(x+12+i,30,x+19+i,39,color);
        tft.drawLine(x+26+i,30,x+19+i,39,color);
    }
    ultraText(usb?"USB-C":"Intern",x+69,39,82,color,sea);
}
static void paint(const Trace &trace,int selected,uint32_t remaining,bool usb,const View &view=View{}){
    GuitionCanvasGuard frame;
    const Layout box{int(tftWidth),int(tftHeight)};
    const int w=box.w,h=box.h,cx=w/2;
    tft.fillScreen(0);
    char buf[24];
    const unsigned seconds=(remaining+999)/1000;
    snprintf(buf,sizeof(buf),"%u:%02u",seconds/60,seconds%60);
    if(view.history){
        snprintf(buf,sizeof(buf),"%s MHz  %s",channels[selected].label,usb?"USB-C":"Intern");
        ultraText(buf,cx,28,w-78,mint,0);
        snprintf(buf,sizeof(buf),"%lu / %lu%s",(unsigned long)view.page+1,(unsigned long)view.pages,view.partial?"  Teil":"");
        ultraText(buf,cx,54,w-76,view.partial?orange:muted,0);
    }else{
        const uint16_t ink=view.recording?0xfaaa:mint;
        header("",view.recording?(seconds>=3600?"REC":buf):"",usb);
        if(!view.recording){
            int x=(194+w-148)/2;
            tft.fillRoundRect(x-31,15,62,48,16,slate);
            ultraText(view.mode==2?"Auto":view.fsk?"FSK":"LoRa",x,39,60,mint,slate);
        }
        tft.fillRoundRect(34,15,160,48,17,sea);
        tft.fillCircle(53,39,6,0xfaaa);
        if(view.recording && seconds>=3600)snprintf(buf,sizeof(buf),"Stopp %uh",seconds/3600);
        ultraText(view.recording?(seconds>=3600?buf:"Stopp"):"Aufnahme",124,39,132,ink,sea);
    }

    // Reuse the large watch face numerals at half size.
    const int cy=h>420?100:91;
    const bool focused=view.focus.active();
    int event=-1;
    for(int i=0;i<(view.history?columns:30);++i){
        if(trace.eventAt(i)){event=i;break;}
        if(i+1<columns && trace.at(i) && trace.at(i+1) && trace.at(i)+22<trace.at(i+1)){
            event=i;break;
        }
    }
    const int db=((focused?view.focus.raw:view.history?trace.peak:trace.at(0))+1)/2;
    snprintf(buf,sizeof(buf),"%d",db);
    const int numberX=cx-68;
    tft.fillRoundRect(numberX-(db>=100?86:db>=10?66:45),cy-3,19,6,3,white);
    Watch::label(buf,numberX,cy+26,white,0,true,0,2);
    ultraText("dBm",cx+23,cy+16,58,muted,0);
    tft.drawFastVLine(cx+63,cy-21,42,grid);
    if(focused || event>=0){
        const int age=focused?view.focus.age:event;
        const int k=focused?(view.focus.kind&127):trace.eventAt(age);
        ultraText(kindName(k),cx+111,cy-14,90,k==TestFrame?mint:orange,0);
        unsigned tenths=view.history?view.page*columns+columns-1-age:age+(focused?(millis()-view.focus.since)/100:0);
        if(view.history && view.startSec>=0){
            const int sec=(view.startSec+86400+(int(tenths)-view.pre+10*86400)/10)%86400;
            snprintf(buf,sizeof(buf),"%02d:%02d:%02d",sec/3600,sec/60%60,sec%60);
        }else snprintf(buf,sizeof(buf),"%s%u.%us",view.history?"":"-",tenths/10,tenths%10);
        ultraText(buf,cx+111,cy+14,92,muted,0);
    }else{
        ultraText("Max",cx+111,cy-14,78,muted,0);
        snprintf(buf,sizeof(buf),"-%d",(trace.peak+1)/2);
        ultraText(buf,cx+111,cy+14,78,orange,0);
    }

    const int top=h>420?146:127,bottom=box.top()-10;
    tft.fillRoundRect(34,top,w-68,bottom-top,18,slate);
    const int x0=104,x1=w-52,y0=top+19,y1=bottom-41;
    for(int i=0;i<3;i++){
        int y=y0+(y1-y0)*i/2;
        snprintf(buf,sizeof(buf),"-%d",30+i*50);
        ultraText(buf,69,y,61,muted,slate);
        tft.drawFastHLine(x0,y,x1-x0+1,grid);
    }
    for(int i=1;i<4;i++){
        int x=x0+(x1-x0)*i/4;
        for(int y=y0+3;y<y1;y+=6) tft.drawFastVLine(x,y,2,grid);
    }
    if(view.history && !view.page){
        const int x=x0+view.pre*(x1-x0)/(columns-1);
        tft.drawFastVLine(x,y0,y1-y0+1,orange);
    }
    if(view.note)ultraText(view.note,cx,bottom-19,w-88,orange,slate);
    else {
      ultraText(view.history?"0 s":"-12 s",x0+24,bottom-19,66,muted,slate);
      if(view.history && !view.page)ultraText("Start",(x0+x1)/2,bottom-19,80,orange,slate);
      if(!view.history){
        if(view.recording || view.mode==2)
            ultraText(view.fsk?"FSK":"LoRa",(x0+x1)/2,bottom-19,80,muted,slate);
        else {
            snprintf(buf,sizeof(buf),"%u:%02u",seconds/60,seconds%60);
            ultraText(buf,(x0+x1)/2,bottom-19,80,muted,slate);
        }
      }
      ultraText(view.history?"12 s":"Jetzt",x1-24,bottom-19,66,muted,slate);
    }
    int px=0,py=0;
    for(int age=columns-1;age>=0;--age){
        int raw=trace.at(age);
        if(!raw){px=0;continue;}
        const int x=x1-age*(x1-x0)/(columns-1);
        const int y=y0+max(0,raw-60)*(y1-y0)/200;
        if(px) for(int d=-1;d<=1;d++) tft.drawLine(px,py+d,x,y+d,mint);
        else tft.fillCircle(x,y,1,mint);
        if(trace.eventAt(age)) tft.fillCircle(x,y,5,trace.eventAt(age)==TestFrame?white:orange);
        if(!age && !trace.eventAt(age)) tft.fillCircle(x,y,5,mint);
        px=x;py=y;
    }
    for(int i=0;i<3;i++){
        const int x=box.left(i),y=box.top(),bw=box.step()-9;
        if(view.history){
            tft.fillRoundRect(x,y,bw,63,16,slate);
            snprintf(buf,sizeof(buf),"%lus",(unsigned long)(view.page*columns+view.count)/10);
            ultraText(i==0?"Zurück":i==1?buf:"Weiter",x+bw/2,y+31,bw-8,mint,slate);
            continue;
        }
        const uint16_t bg=i==selected?sea:slate;
        tft.fillRoundRect(x,y,bw,63,16,bg);
        if(i==selected){
            tft.drawRoundRect(x,y,bw,63,16,mint);
            tft.drawRoundRect(x+1,y+1,bw-2,61,15,mint);
        }
        ultraText(channels[i].label,x+bw/2,y+19,bw-10,i==selected?mint:white,bg);
        ultraText("MHz",x+bw/2,y+44,bw-10,muted,bg);
    }
    ultraPaintNav(true,0,false);
}

constexpr int switchAntenna=-2;
constexpr int toggleRecord=-3,changeMode=-4;
// 14g2: taps released while this loop draws or writes SD survive the 85 ms input clear.
static uint32_t seenTap=0;
static void forgetTaps(){seenTap=ultraTapSeq;}
static int choice(int selected){
    inputLock();
    bool tapped=touchPoint.pressed;
    const bool back=EscPress||SelPress;
    int x=touchPoint.x,y=touchPoint.y;
    if(ultraTapSeq!=seenTap){
        if(!tapped){tapped=true;x=ultraTapX;y=ultraTapY;}
        seenTap=ultraTapSeq;
    }
    int direction=(NextPagePress||NextPress)?1:(PrevPagePress||PrevPress)?-1:0;
    touchPoint.Clear();
    EscPress=false; SelPress=false; NextPress=false; PrevPress=false;
    NextPagePress=false; PrevPagePress=false; AnyKeyPress=false; SerialCmdPress=false;
    inputUnlock();
    if(back) return -1;
    if(tapped){
        const int mx=(194+int(tftWidth)-148)/2;
        if(!ultraOverlayBusy() && x>=mx-31 && x<mx+31 && y>=15 && y<63)return changeMode;
        if(!ultraOverlayBusy() && x>=34 && x<194 && y>=15 && y<63)return toggleRecord;
        if(!ultraOverlayBusy() && y>=(tftHeight>420?146:127) && y<tftHeight-131 && x>=96 && x<tftWidth-40)
            return 10+max(0,min(columns-1,((int(tftWidth)-52-x)*(columns-1)+(int(tftWidth)-156)/2)/(int(tftWidth)-156)));
        if(antennaHit(x,y) && !ultraOverlayBusy()) return switchAntenna;
        const int nav=ultraNavHit(x,y);
        if(nav==1) return -1;
        if(nav>=0) direction=nav-1;
        else {
            const Layout box{int(tftWidth),int(tftHeight)};
            const int index=box.hit(x,y);
            if(index>=0) return index;
        }
    }
    return (selected+direction+3)%3;
}

// LoRa SF9 / BW125. Confirm a packet before assigning any format. Discard payloads.
static const char *frame(Module &mod,SX1262 &radio,uint8_t &kind,uint8_t &strength,int channel,bool fsk=false){
    uint8_t flags[2]={};
    if(mod.SPIreadStream(RADIOLIB_SX126X_CMD_GET_IRQ_STATUS,flags,2)!=RADIOLIB_ERR_NONE)return "SPI Lesefehler";
    const uint16_t irq=uint16_t(flags[0])*256+flags[1];
    const uint16_t bad=RADIOLIB_SX126X_IRQ_CRC_ERR|RADIOLIB_SX126X_IRQ_HEADER_ERR;
    if(!(irq & (RADIOLIB_SX126X_IRQ_RX_DONE|bad|RADIOLIB_SX126X_IRQ_TIMEOUT)))return nullptr;
    if(radio.standby()!=RADIOLIB_ERR_NONE)return "Funkfehler";
    kind=InvalidFrame;
    if((irq&RADIOLIB_SX126X_IRQ_RX_DONE) && !(irq&bad)){
        uint8_t info[2]={},status[3]={},cr=0;
        bool crc=fsk;
        if(mod.SPIreadStream(RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS,info,2)!=RADIOLIB_ERR_NONE ||
           (!fsk && radio.getLoRaRxHeaderInfo(&cr,&crc)!=RADIOLIB_ERR_NONE) ||
           mod.SPIreadStream(RADIOLIB_SX126X_CMD_GET_PACKET_STATUS,status,3)!=RADIOLIB_ERR_NONE)return "SPI Lesefehler";
        if(crc && info[0]){
            uint8_t buf[255];
            int rc=radio.readData(buf,info[0]);
            if(rc==RADIOLIB_ERR_NONE){
                kind=fsk?FskFrame:channel==1 && cr==3 && !UltraPacket::validate(buf,info[0])?TestFrame:LoRaFrame;
                strength=fsk?status[2]:status[0];
            }else if(rc!=RADIOLIB_ERR_CRC_MISMATCH)return "Paket Lesefehler";
        }
    }
    if(radio.startReceive()!=RADIOLIB_ERR_NONE)return "Empfangsfehler";
    return nullptr;
}
static const char *measure(Module &mod,SX1262 &radio){
    int selected=1;
    if(radio.begin(UltraPacket::profile())!=RADIOLIB_ERR_NONE)return "SX1262 fehlt";
    Trace trace;
    Recorder rec;
    View view;
    uint32_t start=millis(),message=0,lastStatus=UINT32_MAX;
    bool tune=true,usb=false;
    uint32_t switched=start;
    auto mode=[&](bool fsk)->bool{
        if(radio.standby()!=RADIOLIB_ERR_NONE)return false;
        const float mhz=channels[selected].mhz;
        if(fsk){
            ConfigFSK_t cfg;
            cfg.frequency=mhz;cfg.bitRate=4.8f;cfg.frequencyDeviation=5.0f;
            cfg.receiverBandwidth=156.2f;cfg.preambleLength=16;cfg.power=-9;
            if(radio.beginFSK(cfg)!=RADIOLIB_ERR_NONE)return false;
        }else{
            auto cfg=UltraPacket::profile();
            cfg.frequency=mhz;
            if(radio.begin(cfg)!=RADIOLIB_ERR_NONE)return false;
        }
        view.fsk=fsk;tune=true;switched=millis();
        Serial.printf("[LiveSD] mode=%d modem=%s\n",view.mode,fsk?"FSK":"LoRa");
        return true;
    };
    auto run=[&]()->const char*{
      while(!ultraStopping() && !returnToMenu && (rec.active || millis()-start<duration)){
        const int target=choice(selected);
        if(target>=10){
            view.focus.select(trace,target-10);
        }else if(target==toggleRecord){
            if(rec.active){
                bool ok=rec.finish(true);
                start=millis();
                view.note=ok?strrchr(rec.path,'/')+1:"SD Schreibfehler";
                ultraToolStatus(channels[selected].label);
            }else{
                view.note=rec.begin(trace,selected,usb,millis());
                lastStatus=UINT32_MAX;
            }
            message=millis();
        }else if(target==-1)break;
        else if(rec.active && target!=selected){
            view.note="Aufnahme läuft";message=millis();
        }else if(target==changeMode){
            int next=(view.mode+1)%3;view=View{};view.mode=next;
            if(!mode(next==1))return "Profilfehler";
            trace=Trace{};
        }else if(target==switchAntenna || target!=selected){
            if(radio.standby()!=RADIOLIB_ERR_NONE)return "Funkfehler";
            if(target==switchAntenna){
                if(!ultraSelectAntenna(!usb))return "Antennenfehler";
                usb=!usb;
            }else{
                if(radio.setFrequency(channels[target].mhz)!=RADIOLIB_ERR_NONE)return "Kanalfehler";
                selected=target;
            }
            trace=Trace{};view.focus=Focus{};view.note=nullptr;tune=true;switched=millis();
        }
        if(view.mode==2 && millis()-switched>=4000 && !mode(!view.fsk))return "Profilfehler";
        if(tune){
            if(radio.startReceive()!=RADIOLIB_ERR_NONE)return "Empfangsfehler";
            tune=false;
            if(!rec.active)ultraToolStatus(channels[selected].label);
            delay(12);
        }
        const uint32_t now=millis();
        if((!rec.active && now-start>=duration) || ultraStopping())break;
        if(!trace.at(0) || (now-trace.epoch)/period>trace.bucket){
            uint8_t raw=0,kind=0,packet=0;
            if(mod.SPIreadStream(RADIOLIB_SX126X_CMD_GET_RSSI_INST,&raw,1)!=RADIOLIB_ERR_NONE || !raw)
                return "Messfehler";
            if(const char *err=frame(mod,radio,kind,packet,selected,view.fsk))return err;
            trace.add(now,packet?packet:raw,kind|(view.fsk?128:0));
            if(rec.active){
                if(const char *err=rec.append(trace)){
                    bool battery=lowBattery();
                    rec.finish(battery);
                    return err;
                }
                unsigned sec=(now-rec.started)/1000;
                if(lastStatus!=sec){
                    char buf[24];snprintf(buf,sizeof(buf),"REC %u:%02u",sec/60,sec%60);
                    ultraToolStatus(buf);lastStatus=sec;
                }
            }
            if(now-message>2300)view.note=nullptr;
            view.recording=rec.active;
            if(!ultraOverlayBusy())paint(trace,selected,rec.active?now-rec.started:duration-(now-start),usb,view);
        }
        delay(8);
      }
      return nullptr;
    };
    const char *err=run();
    if(!rec.finish(true))return "SD Schreibfehler";
    return err;
}

// Chat and these tools run synchronously in the single Ultra tool frame.
// Reserve the chip across configuration, reception and shutdown, SD and radio use separate synchronous SPI transactions in this same task.
static std::atomic_flag inUse=ATOMIC_FLAG_INIT;
template<class Run> static bool withRadio(Run run){
    if(inUse.test_and_set()){displayError("Funk belegt",true);return false;}
    struct Release { ~Release(){inUse.clear();} } release;
    const auto &pins=bruceConfigPins.LoRa_bus;
    const int irq=getLoraIrqPin(),busy=getLoraBusyPin();
    if(pins.cs<0 || pins.io0<0 || irq<0 || busy<0 || !prepareBoardLoRaRadio()){
        displayError("Funk nicht bereit",true);return false;
    }
    SPIClass *bus=acquireSPIBus(pins.sck,pins.miso,pins.mosi);
    if(!bus || !bus->begin(pins.sck,pins.miso,pins.mosi)){
        displayError("SPI nicht bereit",true);return false;
    }
    // Chat may leave an IRQ attached after its loop. It reattaches on next entry.
    if(lora1262) lora1262->clearDio1Action();
    if(lora1276) lora1276->clearDio0Action();
    ArduinoHal hal(*bus);
    Module mod(&hal,pins.cs,irq,pins.io0,busy);
    SX1262 radio(&mod);
    inputLock();
    const bool swipe=ultraSwipeEnabled;
    // Use direct coordinates for both tools. Legacy touchHeatMap would also
    // translate a tap in the centre into SelPress and a top-right tap into Esc.
    ultraSwipeEnabled=true;
    touchPoint.Clear();
    forgetTaps();
    inputUnlock();
    const char *err=run(mod,radio);
    const int standby=radio.standby();
    const int sleepResult=radio.sleep(false);
    if(standby!=RADIOLIB_ERR_NONE || sleepResult!=RADIOLIB_ERR_NONE) err="Funkstopp prüfen";
    if(!prepareBoardLoRaRadio()) err="Antenne prüfen";
    inputLock();
    ultraSwipeEnabled=swipe;
    touchPoint.Clear();
    NextPagePress=false; PrevPagePress=false;
    inputUnlock();
    if(err && !ultraStopping() && !returnToMenu){
        ultraToolStatus(err);
        displayError(err,false);
        // A timeout behind the watch face must also unwind without a keypress.
        for(int i=0;i<60 && !ultraStopping() && !returnToMenu;++i) delay(20);
    }
    // A long foreground operation can outlast the menu dim timer.
    if(!ultraOverlayBusy() && !ultraStopping() && !returnToMenu) previousMillis=millis();
    return !err && !ultraStopping() && !returnToMenu;
}
static void openMeter(){withRadio(measure);}
static void review(const String &path){
    File f=SD.open(path,FILE_READ);
    Block block;
    if(!f || f.isDirectory() || !readBlock(f,0,block) || !block.count){
        displayError("Keine Messwerte",true);return;
    }
    View v;
    v.history=true;
    v.pre=block.pre;
    if(block.hour!=255)v.startSec=block.hour*3600+block.minute*60+block.second;
    v.pages=f.size()/sizeof(Block);
    const int channel=block.channel,usb=block.usb;
    if(v.pages>1000000){displayError("Datei zu gross",true);return;}
    v.partial=f.size()%sizeof(Block) || !readBlock(f,v.pages-1,block) || !block.final;
    if(v.partial && v.pages>1 && !readBlock(f,v.pages-1,block))--v.pages;
    Trace trace;
    bool load=true,draw=true;
    inputLock();const bool swipe=ultraSwipeEnabled;ultraSwipeEnabled=true;touchPoint.Clear();forgetTaps();inputUnlock();
    while(!returnToMenu && !ultraStopping()){
        if(load){
            if(!readBlock(f,v.page,block) || block.channel!=channel || block.usb!=usb ||
               !block.count || (block.final && v.page+1!=v.pages)){
                displayError("Messblock defekt",false);delay(600);break;
            }
            trace=Trace{};trace.head=columns-1;
            v.count=block.count;
            for(int i=0;i<block.count;i++){
                trace.values[i]=block.raw[i];trace.kinds[i]=block.kind[i];
                if(block.raw[i] && block.raw[i]<trace.peak)trace.peak=block.raw[i];
            }
            v.focus=Focus{};draw=true;load=false;
            Serial.printf("[LiveSD] page=%lu/%lu samples=%d partial=%d\n",(unsigned long)v.page+1,
                          (unsigned long)v.pages,v.count,v.partial);
        }
        if(!ultraOverlayBusy() && draw){paint(trace,channel,0,usb,v);draw=false;}
        if(ultraOverlayBusy())draw=true;
        if(v.focus.raw && !v.focus.active()){v.focus=Focus{};draw=true;}
        int hit=choice(1);
        if(hit==-1)break;
        if(hit>=10){v.focus.select(trace,hit-10);draw=true;}
        if(hit==0 && v.page){--v.page;load=true;}
        if(hit==2 && v.page+1<v.pages){++v.page;load=true;}
        delay(15);
    }
    inputLock();ultraSwipeEnabled=swipe;touchPoint.Clear();inputUnlock();
    f.close();
}
} // namespace UltraMeter
