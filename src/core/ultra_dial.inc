#include "ultra_glyphs.inc"
static const Glyph &glyph(char c,bool big) {
    const char *p=strchr(alphabet+(big?0:11),(unsigned char)c);
    return glyphs[p?p-alphabet:11];
}
// Blend edges against the actual surface. Low contrast glyphs get a thin outline.
static void label(const char *s,int cx,int baseline,uint16_t color,uint16_t bg,
                  bool big=false,uint16_t dots=0,int scale=1) {
    using namespace DialColors;
    int width=0;
    for(auto p=s;*p;p++) width+=glyph(*p,big).advance;
    auto *canvas=tft.native();
    for(int pass=0;pass<2;pass++){
        int x=-width/2;
        for(auto p=s;*p;p++){
            const Glyph &g=glyph(*p,big);
            const uint16_t ink=big && *p==':'?dots:color;
            const uint16_t surface=legibleBase(ink,bg);
            const int origin=cx+x/scale;
            x+=g.advance;
            if(!pass && surface==bg)continue;
            int i=0;
            unsigned offset=g.offset;
            while(i<g.w*g.h){
                const uint8_t run=runs[offset++];
                const int alpha=run>>5, n=(run&31)+1;
                if(!alpha){i+=n;continue;}
                const uint16_t shade=blend(ink,surface,alpha);
                for(int j=0;j<n;j++,i++){
                    int u=g.x+i%g.w,v=g.y+i/g.w;
                    if(scale>1 && ((u|v)&1))continue;
                    const int px=origin+u/scale,py=baseline+v/scale;
                    if(pass)canvas->drawPixel(px,py,shade);
                    else if(alpha>=3){
                        const int d=big && scale==1?2:1;
                        canvas->drawPixel(px-d,py,surface);canvas->drawPixel(px+d,py,surface);
                        canvas->drawPixel(px,py-d,surface);canvas->drawPixel(px,py+d,surface);
                    }
                }
            }
        }
    }
}
static char dialLine[64]="";
static volatile bool dialPending=false;
static bool menuHit(int x,int y){
    const int dx=max(0,abs(x-tftWidth/2)-78);
    const int dy=y-(tftHeight+TOUCH_FOOTER_HEIGHT)/2-125;
    return dx*dx+dy*dy<=33*33 && dy<33 && x<tftWidth/2+111;
}
static void dial(const tm &now,bool quiet,const char *tool=nullptr,const char *state=nullptr) {
    const int w=tftWidth,h=tftHeight+TOUCH_FOOTER_HEIGHT;
    const int cx=w/2+(quiet?(now.tm_min%5-2)*2:0);
    const int cy=h/2+(quiet?(now.tm_min%3-1)*3:0);
    static const char *days[]={"So","Mo","Di","Mi","Do","Fr","Sa"};
    static const char *months[]={"Jan","Feb","M\344r","Apr","Mai","Jun","Jul","Aug","Sep","Okt","Nov","Dez"};
    char day[32],clock[10],charge[12];
    int hr=bruceConfig.clock24hr?now.tm_hour:(now.tm_hour+11)%12+1;
    snprintf(clock,sizeof(clock),"%02d:%02d",hr,now.tm_min);
    snprintf(day,sizeof(day),"%s \267 %d. %s%s",days[(unsigned)now.tm_wday<7?now.tm_wday:0],now.tm_mday,
             months[(unsigned)now.tm_mon<12?now.tm_mon:0],bruceConfig.clock24hr?"":now.tm_hour<12?" AM":" PM");
    const int battery=quiet?0:getBattery();
    GuitionCanvasGuard frame;
    using namespace DialColors;
    const auto &c=current;
    const uint16_t bg=quiet?black:c.get(Background);
    const uint16_t digits=c.get(Digits), dots=c.get(Colon), power=c.get(Charge);
    tft.fillScreen(bg);
    tft.setTextDatum(TL_DATUM);
    if(!quiet && faceStyle==1){
        const uint16_t rail=legibleBase(digits,bg);
        if(rail!=bg)tft.fillRoundRect(cx-155,cy+7,310,21,7,rail);
        for(int i=0;i<60;i++){
            int height=i%5?6:13;
            tft.fillRoundRect(cx-149+i*5,cy+24-height,3,height,1,i<=now.tm_min?digits:blend(digits,rail,2));
        }
        label(clock,cx,cy-1,digits,bg,true,dots);
    } else label(clock,cx,cy+(quiet?24:8),digits,bg,true,dots);
    label(day,cx,cy+(quiet?87:-128),c.get(DateInk),bg);
    if(!quiet) {
        if(alarmMinute.load()>=0){
            tft.fillCircle(cx+97,cy+58,14,legibleBase(orange,bg));
            tft.drawCircle(cx+97,cy+58,10,orange);
            tft.drawFastVLine(cx+97,cy+52,7,orange);
            tft.drawFastHLine(cx+97,cy+58,6,orange);
        }
        tft.fillRoundRect(cx-73,cy+36,46,27,6,legibleBase(power,bg));
        tft.drawRoundRect(cx-69,cy+40,34,19,4,power);
        tft.fillRect(cx-34,cy+46,3,7,power);
        if(battery>0) tft.fillRoundRect(cx-66,cy+43,28*min(battery,100)/100,13,2,power);
        snprintf(charge,sizeof(charge),"%d %%",battery);
        label(charge,cx+26,cy+62,power,bg);
        if(tool){
            // Running session instead of the menu button: same tap area.
            tft.fillRoundRect(cx-150,cy+92,300,66,33,sea);
            if(legibleBase(sea,bg)!=bg)tft.drawRoundRect(cx-150,cy+92,300,66,33,mint);
            tft.fillCircle(cx-118,cy+125,8,orange);
            tft.setTextSize(2);
            tft.setTextColor(mint,sea);
            tft.drawString(String(tool).substring(0,18),cx-98,cy+103,1);
            tft.drawString(String(state?state:"").substring(0,18),cx-98,cy+129,1);
        } else {
            tft.fillRoundRect(cx-111,cy+92,222,66,33,sea);
            if(legibleBase(sea,bg)!=bg)tft.drawRoundRect(cx-111,cy+92,222,66,33,mint);
            for(int i=0;i<4;i++) tft.fillRoundRect(cx-68+14*(i%2),cy+113+14*(i/2),10,10,3,mint);
            label("Men\374",cx+22,cy+137,mint,sea);
        }
    } else if(tool){
        // Dimmed: keep the session visible, small and without a bright fill.
        tft.fillCircle(cx-112,cy+127,6,blend(orange,black,3));
        tft.setTextSize(2);
        tft.setTextColor(c.get(DateInk),black);
        String line=String(tool).substring(0,12)+" "+String(state?state:"").substring(0,8);
        tft.drawString(line,cx-98,cy+120,1);
    }
    tft.setTextSize(FP);
    // 13f: no Serial inside the display lock and not on every repaint. The line
    // is kept and printed by dialLog() after the lock, only when it changed.
    char sig[64];
    snprintf(sig,sizeof(sig),"[Dial] %s %s %04x %04x %04x %04x %04x",quiet?"dim":"active",clock,
             digits,bg,c.get(DateInk),power,dots);
    static bool lastTool=false;
    if(strcmp(sig,dialLine) || lastTool!=(tool!=nullptr)){
        strlcpy(dialLine,sig,sizeof(dialLine));
        lastTool=tool!=nullptr;
        dialPending=true;
    }
}
static void dialLog(){
    if(!dialPending) return;
    dialPending=false;
    Serial.println(dialLine);
}
