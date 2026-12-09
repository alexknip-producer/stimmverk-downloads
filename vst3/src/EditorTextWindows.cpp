/* SPDX-License-Identifier: GPL-3.0-only */
#include "EditorText.h"
#include "PhonemeLine.h"
#include <algorithm>
#include <cmath>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
namespace voice {
namespace {
constexpr COLORREF lyricsBackground=RGB(17,30,43);
double lyricScrollDelta(double left,double right,double wordLeft,double wordRight,double lineRight) {
    const double width=right-left;
    if(width<=0)return 0;
    if(wordLeft<left)return wordLeft-left;
    const double remaining=right-wordRight;
    if(remaining>=width/8 || lineRight<=right)return 0;
    return std::min({width/3-remaining,wordLeft-left,lineRight-right});
}
std::wstring wide(const std::string& input) {
    if(input.empty())return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input.data(),int(input.size()),nullptr,0);
    if(n<=0)return {};std::wstring out(size_t(n),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input.data(),int(input.size()),out.data(),n);return out;
}
std::string utf8(const std::wstring& input) {
    if(input.empty())return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,input.data(),int(input.size()),nullptr,0,nullptr,nullptr);
    if(n<=0)return {};std::string out(size_t(n),'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,input.data(),int(input.size()),out.data(),n,nullptr,nullptr);return out;
}
class WindowsText final:public EditorText {
    HWND text=nullptr,parent=nullptr,lanes=nullptr;HFONT font=nullptr,gutterFont=nullptr;HBRUSH background=nullptr;
    HWND phonemeTooltip=nullptr;
    RECT tooltipArea{};
    std::function<void(int)> changed;
    std::function<void(int)> lineClicked,convert;
    bool updating=false,discardLowSurrogate=false;
    int activeLine=-1;
    int wordLine=-1;
    unsigned wordFirst=0,wordLast=0;
    int horizontalWheelRemainder=0;
    static constexpr int gutter=102, iconLeft=86;
    static constexpr UINT_PTR flashTimer=1;
    static constexpr DWORD fadeMilliseconds=180;
    int hoverRow=-1,flashRow=-1;
    DWORD flashStart=0;
    void createPhonemeTooltip() {
        phonemeTooltip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,
            lanes,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!phonemeTooltip)return;
        static wchar_t label[]=L"Florian mode";
        TOOLINFOW tool{sizeof tool};
        tool.uFlags=TTF_SUBCLASS;
        tool.hwnd=lanes;
        tool.lpszText=label;
        if(!SendMessageW(phonemeTooltip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool))) {
            DestroyWindow(phonemeTooltip);
            phonemeTooltip=nullptr;
        }
    }
    void updateTooltipArea(const RECT& area) {
        if(!phonemeTooltip || EqualRect(&tooltipArea,&area))return;
        tooltipArea=area;
        TOOLINFOW tool{sizeof tool};
        tool.hwnd=lanes;
        tool.rect=area;
        SendMessageW(phonemeTooltip,TTM_NEWTOOLRECTW,0,reinterpret_cast<LPARAM>(&tool));
    }
    int iconRow(LPARAM position) {
        return GET_X_LPARAM(position)>=iconLeft && GET_X_LPARAM(position)<gutter-1 ?
               clickedLine(GET_Y_LPARAM(position)) : -1;
    }
    void drawPhonemeIcon(HDC dc,int row,int y,int height) {
        int grey=row==hoverRow ? 127 : 88;
        if(row==flashRow) {
            DWORD age=GetTickCount()-flashStart;
            if(age<fadeMilliseconds)grey+=int((255-grey)*(fadeMilliseconds-age)/fadeMilliseconds);
        }
        COLORREF ink=RGB(grey,grey,grey);
        auto pen=CreatePen(PS_SOLID,1,ink);
        auto previous=SelectObject(dc,pen);
        int x=iconLeft+2,top=y+(height-7)/2;
        for(int offset:{0,6}) {
            MoveToEx(dc,x+offset,top+6,nullptr);LineTo(dc,x+offset+3,top-1);
        }
        SetPixelV(dc,x+4,top+3,ink);
        SelectObject(dc,previous);DeleteObject(pen);
    }
    void invalidateLanes(){if(lanes)InvalidateRect(lanes,nullptr,FALSE);}
    int clickedLine(int y){
        if(!lineClicked || !text || !font)return -1;
        RECT client{},format{};GetClientRect(text,&client);
        SendMessageW(text,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        if(y<format.top || y>=client.bottom)return -1;
        const int height=textMetrics().tmHeight;
        if(height<=0)return -1;
        int first=(int)SendMessageW(text,EM_GETFIRSTVISIBLELINE,0,0);
        int row=first+(y-format.top)/height;
        return row>=0 && row<lineCount ? row:-1;
    }
    void drawLanes(HWND h,HDC dc){
        RECT client{},format{};GetClientRect(h,&client);SendMessageW(text,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        HBRUSH back=CreateSolidBrush(lyricsBackground),active=CreateSolidBrush(RGB(32,52,68));
        FillRect(dc,&client,back);SetBkMode(dc,TRANSPARENT);
        auto oldFont=SelectObject(dc,font);TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);int height=metrics.tmHeight;
        int first=(int)SendMessageW(text,EM_GETFIRSTVISIBLELINE,0,0);
        updateTooltipArea({iconLeft,format.top,gutter-1,std::min(client.bottom,format.top+LONG((lineCount-first)*height))});
        static const wchar_t* notes[]={L"C-2",L"C#-2",L"D-2",L"D#-2",L"E-2",L"F-2",L"F#-2",L"G-2",L"G#-2",L"A-2",L"A#-2",L"B-2"};
        int y=format.top;
        for(int row=first;row<lineCount && y<client.bottom;++row,y+=height){
            RECT band{0,y,client.right,y+height};if(row==activeLine)FillRect(dc,&band,active);
            HPEN pen=CreatePen(PS_SOLID,1,RGB(39,58,72));auto oldPen=SelectObject(dc,pen);
            MoveToEx(dc,0,y+height-1,nullptr);LineTo(dc,client.right,y+height-1);MoveToEx(dc,gutter-1,y,nullptr);LineTo(dc,gutter-1,y+height);SelectObject(dc,oldPen);DeleteObject(pen);
            SelectObject(dc,gutterFont);SetTextColor(dc,row==activeLine ? RGB(170,214,240):RGB(139,157,169));wchar_t label[24];wsprintfW(label,L"%02d   %s",row+1,notes[row]);
            RECT gr{7,y,iconLeft,y+height};DrawTextW(dc,label,-1,&gr,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
            drawPhonemeIcon(dc,row,y,height);
        }
        SelectObject(dc,oldFont);DeleteObject(back);DeleteObject(active);
    }
    void paintLanes(HWND h){
        PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);drawLanes(h,dc);EndPaint(h,&ps);
    }
    static LRESULT CALLBACK laneProcedure(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR context){
        auto* self=reinterpret_cast<WindowsText*>(context);
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_PAINT){self->paintLanes(h);return 0;}
        if(msg==WM_PRINTCLIENT){self->drawLanes(h,reinterpret_cast<HDC>(w));return 0;}
        if(msg==WM_MOUSEMOVE){
            int row=self->iconRow(l);
            if(row!=self->hoverRow){
                self->hoverRow=row;self->invalidateLanes();
                TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,h,0};TrackMouseEvent(&track);
            }
            return 0;
        }
        if(msg==WM_MOUSELEAVE){self->hoverRow=-1;self->invalidateLanes();return 0;}
        if(msg==WM_TIMER && w==flashTimer){
            if(GetTickCount()-self->flashStart>=fadeMilliseconds){KillTimer(h,flashTimer);self->flashRow=-1;}
            self->invalidateLanes();return 0;
        }
        if(msg==WM_LBUTTONDOWN){
            int icon=self->iconRow(l);
            if(icon>=0 && self->convert){
                self->flashRow=icon;self->flashStart=GetTickCount();
                self->invalidateLanes();UpdateWindow(h);
                if(!SetTimer(h,flashTimer,16,nullptr))self->flashRow=-1;
                self->convert(icon);
                return 0;
            }
            int first=(int)SendMessageW(self->text,EM_GETFIRSTVISIBLELINE,0,0);SetFocus(self->text);
            int focusedFirst=(int)SendMessageW(self->text,EM_GETFIRSTVISIBLELINE,0,0);
            if(focusedFirst!=first)SendMessageW(self->text,EM_LINESCROLL,0,first-focusedFirst);
            int y=GET_Y_LPARAM(l);SendMessageW(self->text,WM_LBUTTONDOWN,w,MAKELPARAM(0,y));SendMessageW(self->text,WM_LBUTTONUP,0,MAKELPARAM(0,y));return 0;}
        if(msg==WM_MOUSEWHEEL || msg==WM_MOUSEHWHEEL){SendMessageW(self->text,msg,w,l);return 0;}
        return DefSubclassProc(h,msg,w,l);
    }
    void drawEditDecorations(HDC dc) {
        if(!text || !dc)return;
        auto previous=SelectObject(dc,font);TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);
        RECT client{},format{};GetClientRect(text,&client);SendMessageW(text,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        int first=(int)SendMessageW(text,EM_GETFIRSTVISIBLELINE,0,0);
        HPEN pen=CreatePen(PS_SOLID,1,RGB(39,58,72));auto oldPen=SelectObject(dc,pen);
        for(int row=first,y=format.top;row<lineCount && y<client.bottom;++row,y+=metrics.tmHeight){
            MoveToEx(dc,0,y+metrics.tmHeight-1,nullptr);LineTo(dc,client.right,y+metrics.tmHeight-1);
        }
        SelectObject(dc,oldPen);DeleteObject(pen);
        // Draw the playing word independently of the native EDIT selection.
        // The latter remains fully available for the caret and editing.
        if(wordLine>=0 && wordLine<lineCount && wordFirst<wordLast){
            LRESULT base=SendMessageW(text,EM_LINEINDEX,wordLine,0);
            if(base>=0){
                LRESULT length=SendMessageW(text,EM_LINELENGTH,WPARAM(base),0);
                unsigned a=std::min(wordFirst,unsigned(length)),b=std::min(wordLast,unsigned(length));
                int total=GetWindowTextLengthW(text);
                if(a<b && base+LRESULT(b)<=total){
                    std::wstring value(size_t(total)+1,L'\0');GetWindowTextW(text,value.data(),total+1);
                    DWORD selectedA=0,selectedB=0;SendMessageW(text,EM_GETSEL,reinterpret_cast<WPARAM>(&selectedA),reinterpret_cast<LPARAM>(&selectedB));
                    int saved=SaveDC(dc);IntersectClipRect(dc,format.left,format.top,format.right,client.bottom);
                    SetBkMode(dc,OPAQUE);SetBkColor(dc,RGB(42,91,132));SetTextColor(dc,RGB(239,246,250));
                    auto paintPart=[&](unsigned begin,unsigned end){
                        if(begin>=end)return;LRESULT position=SendMessageW(text,EM_POSFROMCHAR,WPARAM(base+begin),0);
                        int x=short(LOWORD(position)),top=short(HIWORD(position));SIZE extent{};
                        const wchar_t* part=value.data()+base+begin;int n=int(end-begin);
                        if(GetTextExtentPoint32W(dc,part,n,&extent)){
                            RECT area{x,top,x+extent.cx,top+metrics.tmHeight};
                            ExtTextOutW(dc,x,top,ETO_OPAQUE|ETO_CLIPPED,&area,part,n,nullptr);
                        }
                    };
                    unsigned selA=selectedA>DWORD(base) ? std::min(unsigned(selectedA-base),b):a;
                    unsigned selB=selectedB>DWORD(base) ? std::min(unsigned(selectedB-base),b):a;
                    selA=std::max(a,selA);selB=std::max(a,selB);
                    if(selectedA==selectedB || selA>=b || selB<=a)paintPart(a,b);
                    else {paintPart(a,selA);paintPart(selB,b);}
                    RestoreDC(dc,saved);
                }
            }
        }
        int y=format.top+(activeLine-first)*metrics.tmHeight;
        RECT marker{2,y+2,5,y+metrics.tmHeight-2};
        if(activeLine>=0 && marker.bottom>0 && marker.top<client.bottom){
            HBRUSH brush=CreateSolidBrush(RGB(198,25,36));
            if(brush){FillRect(dc,&marker,brush);DeleteObject(brush);}
        }
        SelectObject(dc,previous);
    }
    void paintEditDecorations(){
        if(!text || !IsWindowVisible(text))return;
        bool caret=GetFocus()==text;if(caret)HideCaret(text);
        HDC dc=GetDC(text);if(dc){drawEditDecorations(dc);ReleaseDC(text,dc);}
        if(caret)ShowCaret(text);
    }
    void scrollHorizontally(int delta){
        horizontalWheelRemainder+=delta;
        int steps=horizontalWheelRemainder/WHEEL_DELTA;horizontalWheelRemainder-=steps*WHEEL_DELTA;
        if(steps)SendMessageW(text,EM_LINESCROLL,WPARAM(INT_PTR(steps*3)),0);
    }
    TEXTMETRICW textMetrics() const {
        TEXTMETRICW metrics{};
        if(HDC dc=GetDC(text)){
            auto previous=SelectObject(dc,font);
            GetTextMetricsW(dc,&metrics);
            SelectObject(dc,previous);
            ReleaseDC(text,dc);
        }
        return metrics;
    }
    void revealLine(int line) {
        const int height=textMetrics().tmHeight;
        if(height<=0)return;
        RECT format{};
        SendMessageW(text,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        const int first=int(SendMessageW(text,EM_GETFIRSTVISIBLELINE,0,0));
        const int visible=std::max(1,int(format.bottom-format.top)/height);
        const int top=std::clamp(first,line-visible+1,line);
        if(top!=first)SendMessageW(text,EM_LINESCROLL,0,top-first);
    }
    void revealWord(int line,unsigned first,unsigned last) {
        const LRESULT base=SendMessageW(text,EM_LINEINDEX,line,0);
        if(base<0 || first>=last)return;
        const LRESULT length=SendMessageW(text,EM_LINELENGTH,WPARAM(base),0);
        if(last>unsigned(length))return;
        const int columnWidth=textMetrics().tmAveCharWidth;
        if(columnWidth<=0)return;
        auto xAt=[&](LRESULT index) {
            const LRESULT position=SendMessageW(text,EM_POSFROMCHAR,WPARAM(index),0);
            if(position!=-1)return int(short(LOWORD(position)));
            // EDIT does not report the position after the final character.
            const LRESULT previous=SendMessageW(text,EM_POSFROMCHAR,WPARAM(index-1),0);
            return int(short(LOWORD(previous)))+columnWidth;
        };
        RECT format{};
        SendMessageW(text,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        const double delta=lyricScrollDelta(format.left,format.right,xAt(base+first),xAt(base+last),xAt(base+length));
        const int columns=int(delta<0 ? std::floor(delta/columnWidth):std::round(delta/columnWidth));
        if(columns)SendMessageW(text,EM_LINESCROLL,WPARAM(INT_PTR(columns)),0);
    }
    static std::string normalized(const std::wstring& value) {
        auto result=utf8(value);
        size_t end=0;
        for(size_t i=0;i<result.size();++i) {
            char c=result[i];
            if(c=='\r' && i+1<result.size() && result[i+1]=='\n')continue;
            result[end++]=c=='\r' ? '\n' : c;
        }
        result.resize(end);
        return result;
    }
    std::wstring boundedInput(const std::wstring& input,int replacedRow,int& caret) const {
        int length=GetWindowTextLengthW(text);
        std::wstring current(size_t(length)+1,L'\0');
        GetWindowTextW(text,current.data(),length+1);
        current.resize(length);
        DWORD a=0,b=0;
        SendMessageW(text,EM_GETSEL,reinterpret_cast<WPARAM>(&a),reinterpret_cast<LPARAM>(&b));
        auto limited=boundedLyricInsertion(normalized(current.substr(0,a)),normalized(input),
            normalized(current.substr(b)),phonemeRowFlags ? phonemeRowFlags() : PhonemeRowFlags{},replacedRow,true);
        std::wstring result;
        for(wchar_t c:wide(limited)){
            if(c==L'\n')result+=L'\r';
            result+=c;
        }
        if(result.empty())return result;
        int breaks=int(std::count(result.begin(),result.end(),L'\n'));
        int removed=int(std::count(current.begin()+a,current.begin()+b,L'\n'));
        if(breaks!=removed) {
            // Include the trailing empty lanes in the same undoable edit.
            caret=int(a+result.size());
            result.append(current,b,current.size()-b);
            int rows=int(SendMessageW(text,EM_GETLINECOUNT,0,0))+breaks-removed;
            while(rows>lineCount && result.size()>=2 && result.compare(result.size()-2,2,L"\r\n")==0) {
                result.resize(result.size()-2);
                --rows;
            }
            for(;rows<lineCount;++rows)result+=L"\r\n";
            SendMessageW(text,EM_SETSEL,a,length);
        }
        return result;
    }
    void ensureVisibleRows(){
        if(!text)return;
        int rows=(int)SendMessageW(text,EM_GETLINECOUNT,0,0);if(rows==lineCount)return;
        int length=GetWindowTextLengthW(text),first=(int)SendMessageW(text,EM_GETFIRSTVISIBLELINE,0,0);
        DWORD start=0,end=0;SendMessageW(text,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end));
        if(rows>lineCount) {
            // Multiline edits can push the native control's blank padding below B-2.
            int extra=int(SendMessageW(text,EM_LINEINDEX,lineCount,0))-2;
            updating=true;
            SendMessageW(text,EM_SETSEL,extra,length);
            SendMessageW(text,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(L""));
            SendMessageW(text,EM_SETSEL,std::min(start,DWORD(extra)),std::min(end,DWORD(extra)));
            SendMessageW(text,EM_SCROLLCARET,0,0);
            updating=false;
            invalidateLanes();
            return;
        }
        std::wstring padding;for(int i=rows;i<lineCount;++i)padding+=L"\r\n";
        updating=true;SendMessageW(text,EM_SETSEL,length,length);SendMessageW(text,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(padding.c_str()));
        SendMessageW(text,EM_SETSEL,start,end);updating=false;
        int now=(int)SendMessageW(text,EM_GETFIRSTVISIBLELINE,0,0);if(now!=first)SendMessageW(text,EM_LINESCROLL,0,first-now);
        invalidateLanes();
    }
    static LRESULT CALLBACK procedure(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR, DWORD_PTR context){
        auto* self=reinterpret_cast<WindowsText*>(context);
        if(msg==WM_KEYDOWN && w=='A' && (GetKeyState(VK_CONTROL)&0x8000)){SendMessageW(h,EM_SETSEL,0,-1);return 0;}
        if(msg==WM_CHAR && w==1)return 0;
        if(msg==WM_MOUSEHWHEEL || (msg==WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(w)&MK_SHIFT))){
            int delta=GET_WHEEL_DELTA_WPARAM(w);self->scrollHorizontally(msg==WM_MOUSEWHEEL ? -delta:delta);return 0;
        }
        /* Resolve the row before EDIT can scroll the clicked caret into view. */
        int clicked=msg==WM_LBUTTONDOWN ? self->clickedLine(GET_Y_LPARAM(l)):-1;
        int replacedRow=-1;
        if(!self->updating && ((msg==WM_CHAR && w>=32) || msg==WM_PASTE || msg==EM_REPLACESEL)) {
            DWORD begin=0,end=0;
            SendMessageW(h,EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<LPARAM>(&end));
            if(begin<end) {
                int row=int(SendMessageW(h,EM_LINEFROMCHAR,begin,0));
                auto first=SendMessageW(h,EM_LINEINDEX,row,0);
                auto length=SendMessageW(h,EM_LINELENGTH,begin,0);
                if(first==begin && end>=begin+length)replacedRow=row;
            }
        }
        if(msg==WM_CHAR && self->discardLowSurrogate) {
            self->discardLowSurrogate=false;
            if(w>=0xdc00 && w<=0xdfff)return 0;
        }
        int caret=-1;
        std::wstring bounded;
        if(!self->updating && msg==WM_PASTE) {
            if(!OpenClipboard(h))return 0;
            HANDLE data=GetClipboardData(CF_UNICODETEXT);
            auto* ptr=data ? static_cast<const wchar_t*>(GlobalLock(data)) : nullptr;
            if(ptr)bounded=self->boundedInput(ptr,replacedRow,caret);
            if(ptr)GlobalUnlock(data);
            CloseClipboard();
            if(bounded.empty())return 0;
            msg=EM_REPLACESEL;w=TRUE;l=reinterpret_cast<LPARAM>(bounded.c_str());
        } else if(!self->updating && msg==EM_REPLACESEL && l && *reinterpret_cast<const wchar_t*>(l)) {
            bounded=self->boundedInput(reinterpret_cast<const wchar_t*>(l),replacedRow,caret);
            if(bounded.empty())return 0;
            l=reinterpret_cast<LPARAM>(bounded.c_str());
        } else if(!self->updating && msg==WM_CHAR && (w==VK_RETURN || w>=32) && !(w>=0xdc00 && w<=0xdfff)) {
            // Check the pair's capacity on its leading surrogate.
            std::wstring typed=w>=0xd800 && w<=0xdbff ? L"\U00010000" : std::wstring(1,wchar_t(w));
            bounded=self->boundedInput(typed,replacedRow,caret);
            if(bounded.empty()) {
                self->discardLowSurrogate=w>=0xd800 && w<=0xdbff;
                return 0;
            }
            if(caret>=0){
                msg=EM_REPLACESEL;w=TRUE;l=reinterpret_cast<LPARAM>(bounded.c_str());
            }
        }
        LRESULT result=DefSubclassProc(h,msg,w,l);
        if(caret>=0){
            SendMessageW(h,EM_SETSEL,caret,caret);
            SendMessageW(h,EM_SCROLLCARET,0,0);
        }
        if(clicked>=0 && self->lineClicked)self->lineClicked(clicked);
        if(msg==WM_KILLFOCUS)self->ensureVisibleRows();
        if(!self->updating && (msg==WM_CHAR || msg==EM_REPLACESEL || msg==WM_PASTE || msg==WM_CUT || msg==WM_CLEAR || msg==WM_UNDO || msg==WM_SETTEXT || msg==WM_IME_COMPOSITION))self->ensureVisibleRows();
        if(msg==WM_PRINTCLIENT)self->drawEditDecorations(reinterpret_cast<HDC>(w));
        // EDIT can redraw selections and scroll directly, without WM_PAINT.
        // Restore both the grid and active-line marker after those changes.
        switch(msg){
        case WM_PAINT:
        case EM_SETSEL: case EM_REPLACESEL: case EM_LINESCROLL: case EM_SCROLLCARET:
        case WM_CHAR: case WM_KEYDOWN: case WM_PASTE: case WM_CUT: case WM_CLEAR:
        case WM_UNDO: case WM_SETTEXT: case WM_IME_COMPOSITION:
        case WM_VSCROLL: case WM_HSCROLL: case WM_MOUSEWHEEL: case WM_SIZE:
        case WM_SETFOCUS: case WM_KILLFOCUS: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
            self->paintEditDecorations();self->invalidateLanes();break;
        case WM_MOUSEMOVE:
            if(w & MK_LBUTTON){self->paintEditDecorations();self->invalidateLanes();}break;
        }
        if(!self->updating && self->changed && (msg==WM_CHAR || msg==WM_KEYDOWN || msg==WM_PASTE || msg==WM_CUT || msg==WM_CLEAR || msg==WM_UNDO || msg==WM_SETTEXT || msg==EM_REPLACESEL || msg==WM_IME_COMPOSITION))self->changed(replacedRow);
        return result;
    }
    static LRESULT CALLBACK parentProcedure(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR, DWORD_PTR context){
        auto* self=reinterpret_cast<WindowsText*>(context);
        if(msg==WM_CTLCOLOREDIT && reinterpret_cast<HWND>(l)==self->text){SetBkColor(reinterpret_cast<HDC>(w),lyricsBackground);SetTextColor(reinterpret_cast<HDC>(w),RGB(231,237,241));return reinterpret_cast<LRESULT>(self->background);}
        return DefSubclassProc(h,msg,w,l);
    }
public:
    WindowsText(void* nativeParent,layout::Rect r) {
        parent=static_cast<HWND>(nativeParent);background=CreateSolidBrush(lyricsBackground);
        text=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_WANTRETURN|ES_AUTOHSCROLL|ES_AUTOVSCROLL|ES_NOHIDESEL|WS_VSCROLL,
            int(r.x)+gutter,int(r.y),int(r.width)-gutter,int(r.height),parent,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!text)return;
        if(!SetWindowSubclass(text,procedure,1,reinterpret_cast<DWORD_PTR>(this))){DestroyWindow(text);text=nullptr;return;}
        SetWindowSubclass(parent,parentProcedure,reinterpret_cast<UINT_PTR>(this),reinterpret_cast<DWORD_PTR>(this));
        font=CreateFontW(-14,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
        gutterFont=CreateFontW(-14,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
        SendMessageW(text,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
        SendMessageW(text,EM_SETMARGINS,EC_LEFTMARGIN,MAKELPARAM(8,0));
        SendMessageW(text,EM_SETLIMITTEXT,lineCount*(phonemeTextLimit+2),0);
        lanes=CreateWindowExW(0,L"STATIC",L"StimmverkLyricsLanes",WS_CHILD|WS_VISIBLE|SS_NOTIFY,int(r.x),int(r.y),gutter,int(r.height),parent,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(lanes && !SetWindowSubclass(lanes,laneProcedure,1,reinterpret_cast<DWORD_PTR>(this))){DestroyWindow(lanes);lanes=nullptr;}
        if(lanes)createPhonemeTooltip();
    }
    ~WindowsText()override {
        if(phonemeTooltip)DestroyWindow(phonemeTooltip);
        if(parent)RemoveWindowSubclass(parent,parentProcedure,reinterpret_cast<UINT_PTR>(this));
        if(lanes){RemoveWindowSubclass(lanes,laneProcedure,1);DestroyWindow(lanes);}
        if(text){RemoveWindowSubclass(text,procedure,1);DestroyWindow(text);}
        if(font)DeleteObject(font);
        if(gutterFont)DeleteObject(gutterFont);
        if(background)DeleteObject(background);
    }
    bool valid()const override{return text!=nullptr && lanes!=nullptr && font!=nullptr && gutterFont!=nullptr && background!=nullptr;}
    void setChangeCallback(std::function<void(int)> callback)override {changed=std::move(callback);}
    void setLineClickCallback(std::function<void(int)> callback)override {lineClicked=std::move(callback);}
    void setConvertCallback(std::function<void(int)> fn)override {convert=std::move(fn);}
    std::string value()const override {int n=GetWindowTextLengthW(text);std::wstring str(size_t(n)+1,L'\0');GetWindowTextW(text,str.data(),n+1);str.resize(size_t(n));auto result=utf8(str);std::string clean;for(char c:result)if(c!='\r')clean+=c;while(!clean.empty() && clean.back()=='\n')clean.pop_back();return clean;}
    void setValue(const std::string& value)override {std::string crlf;int rows=1;for(char c:value){if(c=='\n'){crlf+='\r';++rows;}crlf+=c;}for(;rows<lineCount;++rows)crlf+="\r\n";auto str=wide(crlf);DWORD a=0,b=0;SendMessageW(text,EM_GETSEL,reinterpret_cast<WPARAM>(&a),reinterpret_cast<LPARAM>(&b));updating=true;SetWindowTextW(text,str.c_str());updating=false;SendMessageW(text,EM_SETSEL,a,b);}
    void showConvertedRow(int row,const std::string& document)override {
        size_t begin=0;
        for(int i=0;i<row;++i){auto nl=document.find('\n',begin);if(nl==std::string::npos)return;begin=nl+1;}
        auto line=wide(document.substr(begin,document.find('\n',begin)-begin));
        auto offset=SendMessageW(text,EM_LINEINDEX,row,0);
        if(offset<0)return;
        auto length=SendMessageW(text,EM_LINELENGTH,offset,0);
        updating=true;
        SendMessageW(text,EM_SETSEL,offset,offset+length);
        SendMessageW(text,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(line.c_str()));
        SendMessageW(text,EM_SETSEL,offset,offset);
        updating=false;
        SetFocus(text);
    }
    bool hasFocus()const override{return GetFocus()==text;}
    bool independentWordHighlight()const override{return true;}
    void setVisible(bool visible)override {
        if(phonemeTooltip)SendMessageW(phonemeTooltip,TTM_ACTIVATE,visible,0);
        if(!visible && GetFocus()==text)SetFocus(parent);
        ShowWindow(text,visible ? SW_SHOWNOACTIVATE:SW_HIDE);
        ShowWindow(lanes,visible ? SW_SHOWNOACTIVATE:SW_HIDE);
        if(visible)invalidateLanes();
    }
    void setActiveLine(int line)override {
        if(line==activeLine)return;
        const bool movedDown=line>activeLine;
        activeLine=line;
        if(movedDown)revealLine(line);
        InvalidateRect(text,nullptr,FALSE);
        invalidateLanes();
    }
    void selectWord(int line,unsigned first,unsigned last)override {
        wordLine=line;wordFirst=first;wordLast=last;
        revealWord(line,first,last);
        InvalidateRect(text,nullptr,FALSE);
    }
    void clearSelection()override {wordLine=-1;wordFirst=wordLast=0;InvalidateRect(text,nullptr,FALSE);}
};
}
std::unique_ptr<EditorText> createEditorText(void* p,layout::Rect r){return std::make_unique<WindowsText>(p,r);}
}
