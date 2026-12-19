#include "scrollableTextArea.h"
#define _scrollBuffer tft
#if __has_include(<ultra_ui.h>)
#define WATCH_AREA
#include <ultra_ui.h>
extern volatile bool ultraSwipeEnabled;
extern void ultraText(const String &,int,int,int,uint16_t,uint16_t);
#endif
ScrollableTextArea::ScrollableTextArea(const String &title)
    : firstVisibleLine{0}, _redraw{true}, _title(title), _fontSize(FP), _startX(BORDER_PAD_X),
      _startY(BORDER_PAD_Y), _width(tftWidth - 2 * BORDER_PAD_X),
      _height(tftHeight - BORDER_OFFSET_BOTTOM - BORDER_PAD_X - BORDER_PAD_Y) {
#ifdef WATCH_AREA
    _indentWrappedLines=false;
    _startX=44;
    _width=tftWidth-88;
    _startY=44;
#endif
    drawMainBorder();

    if (!_title.isEmpty()) {
        printTitle(_title);
        _startY = tft.getCursorY();
        _height -= (_startY - BORDER_PAD_Y);
    }

#ifdef WATCH_AREA
    _startY+=6;
    _height=tftHeight-_startY-35;
    tft.fillRoundRect(28,_startY-6,tftWidth-56,_height+12,18,0x10e5);
#endif
    setup();
}

ScrollableTextArea::ScrollableTextArea(
    uint8_t fontSize, int16_t startX, int16_t startY, int32_t width, int32_t height, bool drawBorders,
    bool indentWrappedLines
)
    : firstVisibleLine{0}, _redraw{true}, _title(""), _fontSize(fontSize), _startX(startX), _startY(startY),
      _width(width), _height(height), _indentWrappedLines(indentWrappedLines) {
    if (drawBorders) { drawMainBorder(); }
    setup();
}

ScrollableTextArea::~ScrollableTextArea() {
    // We don't use Sprites for big things, unfortunetly theres no much RAM in all devices
}

void ScrollableTextArea::setup() {
    _scrollBuffer.setTextColor(bruceConfig.priColor);
    _scrollBuffer.setTextSize(_fontSize);
    _scrollBuffer.fillRect(_startX, _startY, _width, _height, bruceConfig.bgColor);

    _maxCharactersPerLine = floor(_width / _scrollBuffer.textWidth("w", _fontSize));
    _pixelsPerLine = _scrollBuffer.fontHeight() + 2;
#ifdef WATCH_AREA
    if(_startX==44 && _width==tftWidth-88) _pixelsPerLine=23;
    _maxCharactersPerLine=max(2,int(_width/(LW*max(1,int(_fontSize)))));
    _maxVisibleLines=max(1,int(_height/_pixelsPerLine));
#else
    _maxVisibleLines = floor(_height / _pixelsPerLine);
#endif
}

void ScrollableTextArea::scrollUp() {
    if (firstVisibleLine) {
        firstVisibleLine--;
        _redraw = true;
    }
}

void ScrollableTextArea::scrollDown() {
#ifdef WATCH_AREA
    if (firstVisibleLine + _maxVisibleLines < linesBuffer.size()) {
#else
    if (firstVisibleLine + _maxVisibleLines <= linesBuffer.size()) {
        if (firstVisibleLine == 0) firstVisibleLine++;
#endif
        firstVisibleLine++;
        _redraw = true;
    }
}

void ScrollableTextArea::scrollToLine(size_t lineNumber) {
    _redraw=true;
    if (linesBuffer.empty()) return; // Ensure there's content to scroll

    if (linesBuffer.size() <= _maxVisibleLines || lineNumber > linesBuffer.size() - _maxVisibleLines) {
        firstVisibleLine =
            (linesBuffer.size() > _maxVisibleLines) ? linesBuffer.size() - _maxVisibleLines : 0;
    } else {
        firstVisibleLine = lineNumber;
    }
}

String ScrollableTextArea::getLine(size_t lineNumber) {
    return lineNumber < linesBuffer.size() ? linesBuffer[lineNumber] : String("");
}

size_t ScrollableTextArea::getMaxLines() { return linesBuffer.size(); }

void ScrollableTextArea::show(bool force) {
    draw(force);

    while (check(SelPress)) {
        update();
        yield();
    }
#ifdef WATCH_AREA
    const bool oldSwipe=ultraSwipeEnabled;
    ultraSwipeEnabled=true;
    while (!check(SelPress) && !check(EscPress) && !returnToMenu) {
        if(check(NextPagePress)) scrollToLine(firstVisibleLine+_maxVisibleLines);
        if(check(PrevPagePress)) scrollToLine(firstVisibleLine>_maxVisibleLines?firstVisibleLine-_maxVisibleLines:0);
        if(touchPoint.pressed) {
            const int x=touchPoint.x, y=touchPoint.y;
            touchPoint.Clear();
            if(y>=tftHeight && x>=UltraUI::footerEdge(tftWidth,1) && x<UltraUI::footerEdge(tftWidth,2)) break;
            if(x<tftWidth/2) scrollUp(); else scrollDown();
        }
        update();
        vTaskDelay(pdMS_TO_TICKS(12));
    }
    ultraSwipeEnabled=oldSwipe;
#else
    while (!check(SelPress)) {
        update();
        yield();
    }
#endif
}

uint32_t ScrollableTextArea::getMaxVisibleTextLength() { return _maxVisibleLines * _maxCharactersPerLine; }

void ScrollableTextArea::update(bool force) {
#ifdef HAS_ENCODER
    int32_t rotarySteps = drainRotarySteps();
    if (rotarySteps != 0) {
        check(PrevPress);
        check(NextPress);
        check(UpPress);
        check(DownPress);
        while (rotarySteps > 0) {
            scrollUp();
            rotarySteps--;
        }
        while (rotarySteps < 0) {
            scrollDown();
            rotarySteps++;
        }
        vTaskDelay(4 / portTICK_PERIOD_MS);
        PrevPress = false;
        NextPress = false;
        UpPress = false;
        DownPress = false;
    }
#endif

    if (check(PrevPress) || check(UpPress)) scrollUp();
    else if (check(NextPress) || check(DownPress)) scrollDown();

    draw(force);
}

void ScrollableTextArea::fromFile(File file) {
    linesBuffer.clear();
    while (file.available()) addLine(file.readStringUntil('\n'));

    draw(true);
    delay(100);
    draw(true);
}

void ScrollableTextArea::clear() {
    firstVisibleLine = 0;
    linesBuffer.clear();
}

void ScrollableTextArea::fromString(const String &text) {
    clear();
    int startIdx = 0;
    int endIdx = 0;

    while (endIdx < text.length()) {
        if (text[endIdx] == '\n') {
            addLine(text.substring(startIdx, endIdx));
            startIdx = endIdx + 1;
        }

        endIdx++;
    }

    // Add the last line if there's remaining text (text does not ends with \n)
    if (startIdx < text.length()) { addLine(text.substring(startIdx, endIdx)); }
}

// for devices it will act as a scrollable text area
void ScrollableTextArea::addLine(const String &text) {
    if (text.isEmpty()) {
        linesBuffer.emplace_back("");
        return;
    }

    String buff;
    size_t start = 0;
    bool firstLine = true;

    // Automatically split into multiple lines
    while (start < text.length()) {
        size_t len = _maxCharactersPerLine;

        if (!firstLine && _indentWrappedLines) {
            buff = " " + text.substring(start, start + len - 1); // Reduce length for space
            start += len - 1;
        } else {
            buff = text.substring(start, start + len);
            start += len;
        }
        if (buff.endsWith("\r")) buff.remove(buff.length() - 1);

        linesBuffer.emplace_back(buff);
        firstLine = false;
    }

    _redraw = true;
}

void ScrollableTextArea::draw(bool force) {
    if (!_redraw && !force) return;

#ifdef WATCH_AREA
    {
        GuitionCanvasGuard frame;
        const bool panel=_startX==44 && _width==tftWidth-88;
        const uint16_t bg=panel?0x10e5:bruceConfig.bgColor;
        const auto size=tft.getTextSize();
        const auto datum=tft.getTextDatum();
        tft.setTextDatum(TL_DATUM);
        tft.setTextSize(_fontSize);
        tft.fillRect(_startX,_startY,_width,_height,bg);
        lastVisibleLine=firstVisibleLine;
        for(size_t j=0;j<_maxVisibleLines && lastVisibleLine<linesBuffer.size();j++) {
            const String &s=linesBuffer[lastVisibleLine++];
            tft.setTextColor(panel?(s.startsWith("[") ? 0x7739 : TFT_WHITE):bruceConfig.priColor,bg);
            tft.drawString(s,_startX,_startY+j*_pixelsPerLine);
        }
        if(panel && linesBuffer.size()>_maxVisibleLines) {
            int h=max(12,int(_height*_maxVisibleLines/linesBuffer.size()));
            int y=_startY+int((_height-h)*firstVisibleLine/(linesBuffer.size()-_maxVisibleLines));
            tft.fillRect(tftWidth-40,_startY,4,_height,0x1145);
            tft.fillRoundRect(tftWidth-40,y,4,h,2,0x7739);
        }
        tft.setTextDatum(datum);
        tft.setTextSize(size);
        _redraw=false;
        return;
    }
#endif
    // Paint opaque rows instead of blanking the whole view before
    // every scroll. Idle views are drawn once, including show(true) callers.
    _scrollBuffer.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
    uint8_t _fSize = tft.getTextSize();
    uint8_t oldDatum = tft.getTextDatum();
    tft.setTextSize(_fontSize);
    tft.setTextDatum(TL_DATUM);
    auto drawRow = [&](const String &text, int32_t y) {
        int32_t width = _scrollBuffer.drawString(text, _startX, y);
        if (width < _width)
            _scrollBuffer.fillRect(_startX + width, y, _width - width, _pixelsPerLine, bruceConfig.bgColor);
    };

    uint16_t yOffset = 0;
    size_t lines = 0;

    // if there is text above
    if (firstVisibleLine) {
        drawRow("...", _startY + yOffset);
        yOffset += _pixelsPerLine;
        lines++;
    }

    int32_t tmpHeight = _height;
    // if there is text below
    if (linesBuffer.size() - firstVisibleLine >= _maxVisibleLines) {
        drawRow("...", _startY + _height - _pixelsPerLine);
        tmpHeight -= _pixelsPerLine;
        lines++;
    }

    size_t idx{firstVisibleLine};
    while (yOffset < tmpHeight && lines < _maxVisibleLines && idx < linesBuffer.size()) {
        drawRow(linesBuffer[idx], _startY + yOffset);
        yOffset += _pixelsPerLine;
        lines++;
        idx++;
    }

    if (yOffset < tmpHeight)
        _scrollBuffer.fillRect(_startX, _startY + yOffset, _width, tmpHeight - yOffset, bruceConfig.bgColor);
    lastVisibleLine = firstVisibleLine + lines;
    tft.setTextSize(_fSize);
    tft.setTextDatum(oldDatum);

    _redraw = false;
}
