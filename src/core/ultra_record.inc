// Included by UltraMeter. A complete block is one screen. Raw=0 means a gap.
// All multibyte fields are little endian on ESP32-S3. No packet bytes on disk.
enum Kind : uint8_t { Level=0, LoRaFrame=1, TestFrame=2, InvalidFrame=3, FskFrame=4 };
static const char *kindName(uint8_t k){
    switch(k & 0x7f){
    case FskFrame:return "FSK";
    case LoRaFrame:return "LoRa";
    case TestFrame:return "TW14";
    case InvalidFrame:return "Offen";
    default:return "Unbek.";
    }
}
struct Block {
    uint8_t magic[4]={'T','W','R',1};
    uint32_t index=0;
    uint8_t channel=0,usb=0,pre=0,count=0,final=0,second=0;
    uint8_t raw[columns]={},kind[columns]={};
    uint8_t hour=255,minute=255;
    uint16_t checksum=0;
    bool valid(uint32_t expected) const {
        if(memcmp(magic,"TWR\1",4) || index!=expected || channel>=3 || usb>1 || pre>=columns ||
           !count || count>columns || final>1 || (!final && count!=columns) || second>=60 ||
           ((hour!=255 || minute!=255) && (hour>23 || minute>59)) ||
           checksum!=UltraPacket::crc16(reinterpret_cast<const uint8_t*>(this),sizeof(*this)-2)) return false;
        for(int i=0;i<count;i++) if((kind[i]&127)>FskFrame || (!raw[i] && kind[i])) return false;
        return true;
    }
};
static_assert(sizeof(Block)==260 && offsetof(Block,checksum)==258,"TWR1 disk layout");
static bool readBlock(File &f,uint32_t page,Block &b){
    return page<f.size()/sizeof(Block) && f.seek(page*sizeof(Block)) &&
           f.read(reinterpret_cast<uint8_t*>(&b),sizeof(b))==sizeof(b) && b.valid(page);
}
static bool makeFolder(const char *s){return SD.exists(s) || SD.mkdir(s);}
static bool lowBattery(){int percent=getBattery();return percent>0 && percent<=5;}
struct Recorder {
    Block block;
    bool active=false;
    char path[80]={};
    uint32_t started=0,last=0;
    // The caller serialises all SD operations with radio commands.
    bool flush(bool final){
        block.final=final;
        block.checksum=UltraPacket::crc16(reinterpret_cast<const uint8_t*>(&block),sizeof(block)-2);
        const size_t offset=block.index*sizeof(block);
        File out=SD.open(path,FILE_APPEND);
        if(!out || out.size()!=offset) return false;
        const bool written=out.write(reinterpret_cast<const uint8_t*>(&block),sizeof(block))==sizeof(block);
        out.close();
        if(!written)return false;
        File f=SD.open(path,FILE_READ);
        Block b;
        if(!f || f.size()!=offset+sizeof(block) || !readBlock(f,block.index,b) ||
           memcmp(&block,&b,sizeof(b)))return false;
        f.close();
        ++block.index;block.count=0;
        memset(block.raw,0,sizeof(block.raw));memset(block.kind,0,sizeof(block.kind));
        return true;
    }
    const char *begin(const Trace &trace,int selected,bool usb,uint32_t now){
        if(!trace.at(0))return "Noch kein Pegel";
        if(!sdcardMounted)return "SD fehlt";
        if(lowBattery())return "Akku schwach";
        if(SD.totalBytes()<=SD.usedBytes()+65536ULL)return "SD voll";
        tm date=ultraLocal(_rtc.getTimeStruct());
        const bool clock=date.tm_year>=124 && date.tm_year<200 && date.tm_mon>=0 && date.tm_mon<12 &&
            date.tm_mday>=1 && date.tm_mday<=31 && date.tm_hour>=0 && date.tm_hour<24 &&
            date.tm_min>=0 && date.tm_min<60 && date.tm_sec>=0 && date.tm_sec<60;
        char folder[40]="/SubGHz/Live/OhneZeit",base[20];
        if(clock)strftime(folder,sizeof(folder),"/SubGHz/Live/%Y-%m-%d",&date);
        if(!makeFolder("/SubGHz") || !makeFolder("/SubGHz/Live") || !makeFolder(folder))return "SD Ordner fehlt";
        if(clock)snprintf(base,sizeof(base),"868.%d_%02d%02d",1+2*selected,date.tm_hour,date.tm_min);
        else snprintf(base,sizeof(base),"868.%d_N",1+2*selected);
        bool found=false;
        for(unsigned i=1;i<=999 && !ultraStopping();++i){
            if(clock && i==1)snprintf(path,sizeof(path),"%s/%s.rssi",folder,base);
            else snprintf(path,sizeof(path),"%s/%s%s%u.rssi",folder,base,clock?"_":"",i);
            if(!SD.exists(path)){found=true;break;}
        }
        if(!found)return "Name belegt";
        File file=SD.open(path,FILE_APPEND);
        if(!file || file.size())return "SD Fehler";
        file.close();
        block=Block{};
        block.channel=selected;block.usb=usb;
        block.second=clock?date.tm_sec:0;
        if(clock){block.hour=date.tm_hour;block.minute=date.tm_min;}
        block.pre=trace.bucket>=columns-1?columns-1:trace.bucket;
        for(int age=block.pre;age>=0;--age){
            block.raw[block.count]=trace.at(age);
            block.kind[block.count++]=trace.kindAt(age);
        }
        last=trace.bucket;started=now;active=true;
        Serial.printf("[LiveSD] start %s pre=%u\n",path,unsigned(block.pre));
        return nullptr;
    }
    bool full()const{return block.count==columns;}
    const char *checkpoint(){
        if(lowBattery())return "Akku schwach";
        if(!flush(false))return "SD Schreibfehler";
        return nullptr;
    }
    const char *append(const Trace &trace){
        // Bounded recovery even on an extremely slow or failing card.
        const uint32_t gap=trace.bucket-last;
        if(!gap || gap>600)return "Messpause";
        if(block.index>=1000000)return "Dateigrenze";
        for(uint32_t n=gap;n>0;--n){
            if(full()){
                const char *err=checkpoint();
                if(err)return err;
            }
            block.raw[block.count]=n==1?trace.at(0):0;
            block.kind[block.count++]=n==1?trace.kindAt(0):0;
        }
        last=trace.bucket;
        return nullptr;
    }
    bool finish(bool clean){
        if(!active)return true;
        active=false;
        const bool ok=clean && flush(true);
        Serial.printf("[LiveSD] %s %s blocks=%lu\n",ok?"saved":"partial",path,(unsigned long)block.index);
        return ok;
    }
};
