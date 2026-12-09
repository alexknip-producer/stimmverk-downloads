/* SPDX-License-Identifier: GPL-3.0-only */
#include "../src/Plugin.cpp"
#include "pluginterfaces/base/funknownimpl.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(condition) do { if(!(condition)) {std::fprintf(stderr,"CHECK failed at line %d: %s\n",__LINE__,#condition);std::abort();} } while(false)
#include <string>
#include <fstream>
#include <vector>
#include <memory>
#ifdef _WIN32
// Construct large snapshots on the heap to fit the Windows test stack.
static std::unique_ptr<voice::Bank> snapshotOnHeap(voice::Plugin* plugin) {
    return std::unique_ptr<voice::Bank>(new voice::Bank(plugin->snapshot()));
}
void* moduleHandle=nullptr;
extern bool InitModule();
extern bool DeinitModule();
class EditCounter:public Steinberg::U::Implements<Steinberg::U::Directly<Steinberg::Vst::IComponentHandler>> {
public:
    int begins=0,updates=0,ends=0;
    Steinberg::tresult PLUGIN_API beginEdit(Steinberg::Vst::ParamID)override{++begins;return Steinberg::kResultOk;}
    Steinberg::tresult PLUGIN_API performEdit(Steinberg::Vst::ParamID,Steinberg::Vst::ParamValue)override{++updates;return Steinberg::kResultOk;}
    Steinberg::tresult PLUGIN_API endEdit(Steinberg::Vst::ParamID)override{++ends;return Steinberg::kResultOk;}
    Steinberg::tresult PLUGIN_API restartComponent(Steinberg::int32)override{return Steinberg::kResultOk;}
};
static BOOL CALLBACK findEdit(HWND window,LPARAM data) {
    wchar_t name[32]{};GetClassNameW(window,name,32);
    if(!std::wcscmp(name,L"Edit")){*reinterpret_cast<HWND*>(data)=window;return FALSE;}
    return TRUE;
}
static void pump(DWORD milliseconds){DWORD end=GetTickCount()+milliseconds;while(int32_t(end-GetTickCount())>0){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}Sleep(5);}}
static void checkGrid(HWND target,HWND edit,int x){
    RECT client{},format{};GetClientRect(target,&client);SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
    HDC screen=GetDC(target),memory=CreateCompatibleDC(screen);HBITMAP bitmap=CreateCompatibleBitmap(screen,client.right,client.bottom);
    auto old=SelectObject(memory,bitmap);auto oldFont=SelectObject(memory,reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0)));
    TEXTMETRICW metrics{};GetTextMetricsW(memory,&metrics);SelectObject(memory,oldFont);
    SendMessageW(target,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(memory),PRF_CLIENT|PRF_ERASEBKGND);
    CHECK(GetPixel(memory,x,format.top+metrics.tmHeight-1)==RGB(39,58,72));
    CHECK(GetPixel(memory,x,format.top+metrics.tmHeight*2-1)==RGB(39,58,72));
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(target,screen);
}
static bool editHasInkAt(HWND edit,int x,int y,int width,int height){
    RECT bounds{};GetClientRect(edit,&bounds);HDC screen=GetDC(edit),memory=CreateCompatibleDC(screen);
    HBITMAP bitmap=CreateCompatibleBitmap(screen,bounds.right,bounds.bottom);auto old=SelectObject(memory,bitmap);
    SendMessageW(edit,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(memory),PRF_CLIENT|PRF_ERASEBKGND);
    bool found=false;for(int py=y;py<y+height && !found;++py)for(int px=x;px<x+width;++px){
        COLORREF c=GetPixel(memory,px,py);if(c!=CLR_INVALID && GetRValue(c)>180 && GetGValue(c)>180 && GetBValue(c)>180){found=true;break;}}
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(edit,screen);return found;
}
static int playingWordPixels(HWND edit){
    RECT bounds{};GetClientRect(edit,&bounds);HDC screen=GetDC(edit),memory=CreateCompatibleDC(screen);
    HBITMAP bitmap=CreateCompatibleBitmap(screen,bounds.right,bounds.bottom);auto old=SelectObject(memory,bitmap);
    SendMessageW(edit,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(memory),PRF_CLIENT|PRF_ERASEBKGND);
    int count=0;for(int y=0;y<bounds.bottom;++y)for(int x=0;x<bounds.right;++x)count+=GetPixel(memory,x,y)==RGB(42,91,132);
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(edit,screen);return count;
}
static void captureEditor(HWND panel,const char* filename){
    RECT bounds{};GetClientRect(panel,&bounds);int w=bounds.right,h=bounds.bottom;
    CHECK(w>=voice::layout::width && h>=voice::layout::height);
    HDC source=GetDC(panel),memory=CreateCompatibleDC(source);HBITMAP bmp=CreateCompatibleBitmap(source,w,h);
    HGDIOBJ old=SelectObject(memory,bmp);PrintWindow(panel,memory,2);SelectObject(memory,old);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    std::vector<unsigned char> pixels(size_t(w)*size_t(h)*4);GetDIBits(source,bmp,0,UINT(h),pixels.data(),&info,DIB_RGB_COLORS);
    BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(info.bmiHeader);file.bfSize=file.bfOffBits+DWORD(pixels.size());
    std::ofstream output(filename,std::ios::binary);output.write(reinterpret_cast<const char*>(&file),sizeof file);output.write(reinterpret_cast<const char*>(&info.bmiHeader),sizeof info.bmiHeader);output.write(reinterpret_cast<const char*>(pixels.data()),std::streamsize(pixels.size()));
    DeleteObject(bmp);DeleteDC(memory);ReleaseDC(panel,source);
}
int main(){
    moduleHandle=GetModuleHandleW(nullptr);CHECK(InitModule());
    auto* plugin=new voice::Plugin;CHECK(plugin->initialize(nullptr)==Steinberg::kResultOk);
    auto* secondPlugin=new voice::Plugin;CHECK(secondPlugin->initialize(nullptr)==Steinberg::kResultOk);
    auto* firstHandler=new EditCounter;auto* secondHandler=new EditCounter;
    plugin->setComponentHandler(firstHandler);secondPlugin->setComponentHandler(secondHandler);
    HWND parent=CreateWindowExW(0,L"STATIC",L"Editor test",WS_OVERLAPPEDWINDOW,0,0,1150,800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);CHECK(parent);
    HWND secondParent=CreateWindowExW(0,L"STATIC",L"Second instance",WS_OVERLAPPEDWINDOW,0,0,1150,800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);CHECK(secondParent);
    auto* view=plugin->createView(Steinberg::Vst::ViewType::kEditor);CHECK(view);
    auto* secondView=secondPlugin->createView(Steinberg::Vst::ViewType::kEditor);CHECK(secondView);
    CHECK(view->attached(parent,Steinberg::kPlatformTypeHWND)==Steinberg::kResultOk);pump(200);
    CHECK(secondView->attached(secondParent,Steinberg::kPlatformTypeHWND)==Steinberg::kResultOk);pump(100);
    HWND edit=nullptr;EnumChildWindows(parent,findEdit,reinterpret_cast<LPARAM>(&edit));CHECK(edit);
    wchar_t initial[256]{};GetWindowTextW(edit,initial,256);CHECK(std::wstring(initial).find(L"eins zwei")!=std::wstring::npos);
    HWND panel=GetParent(edit);CHECK(panel);
    ShowWindow(parent,SW_SHOW);UpdateWindow(parent);pump(200);captureEditor(panel,"vstgui-editor-preview.bmp");
    // Capture the actual missing-data labels from the plugin's Windows editor.
    // The full release workflow runs once without ROMs and once with both.
    for(int model : {JV_VTRX_SV01, JV_VTRX_SV02}) {
        if(jv_voice_available(model)) continue;
        plugin->setParamNormalized(voice::vtrxProfileID,jv_vtrx_normalized(model));
        pump(200);
        captureEditor(panel,model==JV_VTRX_SV01 ? "vstgui-sv01-preview-missing.bmp" : "vstgui-sv02-preview-missing.bmp");
    }
    plugin->setParamNormalized(voice::vtrxProfileID,voice::controlDefaults[voice::Vtrx]);
    pump(120);
    {
        auto click=[&](voice::layout::Rect r) {
            const auto point=MAKELPARAM(int(r.x+r.width/2),int(r.y+r.height/2));
            SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,point);
            SendMessageW(panel,WM_LBUTTONUP,0,point);
            pump(50);
        };
        const auto textMode=voice::layout::headerHit(3,82);
        CHECK(plugin->control(voice::Newspeak)==0);
        click(textMode);CHECK(plugin->control(voice::Newspeak)==voice::speakValue);
        click(textMode);CHECK(plugin->control(voice::Newspeak)==voice::robotValue);
        click(textMode);CHECK(plugin->control(voice::Newspeak)==voice::newspeakValue);
        click(textMode);CHECK(plugin->control(voice::Newspeak)==0);
    }
    // A played word is painted while the caret remains in the native editor.
    {using namespace Steinberg;using namespace Steinberg::Vst;
     ProcessSetup setup{kRealtime,kSample32,256,48000};CHECK(plugin->setupProcessing(setup)==kResultOk);
     CHECK(plugin->setActive(true)==kResultOk && plugin->setProcessing(true)==kResultOk);
     SetFocus(edit);SendMessageW(edit,EM_SETSEL,2,2);
     float left[256]{},right[256]{};float* channels[]={left,right};AudioBusBuffers output{};
     output.numChannels=2;output.channelBuffers32=channels;EventList events;
     Event note{};note.type=Event::kNoteOnEvent;note.noteOn.pitch=60;note.noteOn.velocity=1;note.noteOn.noteId=1;events.addEvent(note);
     ProcessData data{};data.numSamples=256;data.numOutputs=1;data.outputs=&output;data.symbolicSampleSize=kSample32;data.inputEvents=&events;
     CHECK(plugin->process(data)==kResultOk);pump(100);DWORD first=0,last=0;
     SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
     CHECK(GetFocus()==edit && first==2 && last==2 && playingWordPixels(edit)>10);
     SendMessageW(edit,EM_SETSEL,1,3);pump(50);
     SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
     CHECK(first==1 && last==3 && playingWordPixels(edit)>10);
     CHECK(plugin->setProcessing(false)==kResultOk && plugin->setActive(false)==kResultOk);}
    HWND lanes=FindWindowExW(panel,nullptr,L"STATIC",L"StimmverkLyricsLanes");CHECK(lanes && IsWindowVisible(lanes));
    SetFocus(edit);pump(50);
    CHECK(GetFocus()==edit);checkGrid(edit,edit,160);SetFocus(panel);pump(50);CHECK(IsWindowVisible(lanes));checkGrid(edit,edit,160);
    {
        RECT format{};SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        RECT gutter{};GetClientRect(lanes,&gutter);
        auto clickPhonemes=[&] {
            LPARAM point=MAKELPARAM(gutter.right-8,format.top+3);
            SendMessageW(lanes,WM_LBUTTONDOWN,MK_LBUTTON,point);
            SendMessageW(lanes,WM_LBUTTONUP,0,point);
        };
        int model=plugin->currentModel();
        auto original=plugin->displayedDocument(model);
        clickPhonemes();CHECK(plugin->displayedDocument(model).find('[')!=std::string::npos);
        clickPhonemes();CHECK(plugin->displayedDocument(model)==original);
        for(bool clearFirst : {true,false}) {
            clickPhonemes();
            SendMessageW(edit,EM_SETSEL,0,SendMessageW(edit,EM_LINELENGTH,0,0));
            if(clearFirst)SendMessageW(edit,WM_CLEAR,0,0);
            std::string typed;
            for(char c : std::string("the machine")) {
                SendMessageW(edit,WM_CHAR,c,0);
                typed+=c;
                CHECK(plugin->displayedDocument(model)==typed);
            }
        }
        CHECK(plugin->setDocument(original,model));pump(120);
    }
    // Clicking the text or note gutter selects a line, including after scrolling.
    {
        RECT format{},client{};SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));GetClientRect(edit,&client);
        HDC dc=GetDC(edit);CHECK(dc);auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0)));
        TEXTMETRICW metrics{};CHECK(GetTextMetricsW(dc,&metrics));SelectObject(dc,old);ReleaseDC(edit,dc);CHECK(metrics.tmHeight>0);
        auto rowY=[&](int row){int first=int(SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0));return int(format.top)+(row-first)*metrics.tmHeight+metrics.tmHeight/2;};
        auto click=[&](HWND target,int row){int y=rowY(row);CHECK(y>=format.top && y<client.bottom);
            int x=target==edit ? int(format.left)+10:15;
            SendMessageW(target,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(target,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);};
        click(edit,1);CHECK(plugin->currentLine()==1 && secondPlugin->currentLine()==0);
        CHECK(std::abs(plugin->getParamNormalized(1)-1.0/(voice::lineCount-1))<1e-9);
        auto revision=plugin->version();int begins=firstHandler->begins;
        click(edit,1);CHECK(plugin->currentLine()==1 && plugin->version()==revision && firstHandler->begins==begins);
        click(lanes,3);CHECK(plugin->currentLine()==3);
        CHECK(std::abs(plugin->getParamNormalized(1)-3.0/(voice::lineCount-1))<1e-9);
        SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(50);
        CHECK(!IsWindowVisible(edit));
        SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(50);
        CHECK(IsWindowVisible(edit) && plugin->currentLine()==3);
        SetFocus(panel);SendMessageW(edit,WM_VSCROLL,SB_BOTTOM,0);pump(50);CHECK(SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0)>0);
        click(lanes,11);CHECK(plugin->currentLine()==11);
        SendMessageW(edit,WM_VSCROLL,SB_TOP,0);pump(50);click(lanes,0);CHECK(plugin->currentLine()==0);
        wchar_t afterClicks[256]{};GetWindowTextW(edit,afterClicks,256);CHECK(std::wstring(afterClicks)==initial);
    }
    {auto area=voice::layout::voiceLamps[4].hit;int x=int(area.x+area.width/2),y=int(area.y+area.height/2);
     CHECK(plugin->setParamNormalized(voice::firstControlID+voice::Voices,1)==Steinberg::kResultOk);
     auto click=[&]{SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);};
     click();CHECK(plugin->control(voice::Unison)==1 && plugin->control(voice::Unison2)==0);
     click();CHECK(plugin->control(voice::Unison2)==1 && plugin->control(voice::Unison3)==0);
     click();CHECK(plugin->control(voice::Unison3)==1 && plugin->control(voice::Voices)==1);
     click();CHECK(plugin->control(voice::UnisonModels)==1 && plugin->control(voice::Voices)==1);
     click();CHECK(plugin->control(voice::Unison)==0 && plugin->control(voice::Unison2)==0 &&
                   plugin->control(voice::Unison3)==0 && plugin->control(voice::UnisonModels)==0);
     plugin->setParamNormalized(voice::firstControlID+voice::Voices,voice::controlDefaults[voice::Voices]);}
    {auto area=voice::layout::modelMenu;
     int x=int(area.x+area.width/2),y=int(area.y+area.height/2);
     POINT point{x,y};ClientToScreen(panel,&point);
     auto wheel=[&](int delta){SendMessageW(panel,WM_MOUSEWHEEL,MAKEWPARAM(0,delta),MAKELPARAM(point.x,point.y));pump(100);};
     plugin->setParamNormalized(voice::vtrxProfileID,0);pump(120);
     for(int mode=1;mode<JV_VTRX_COUNT;++mode){
         wheel(WHEEL_DELTA);
         CHECK(plugin->control(voice::Vtrx)==jv_vtrx_normalized(mode) && secondPlugin->control(voice::Vtrx)==voice::controlDefaults[voice::Vtrx]);
     }
     wheel(WHEEL_DELTA);CHECK(plugin->control(voice::Vtrx)==1);
     // Host automation must refresh the menu before the next wheel gesture.
     plugin->setParamNormalized(voice::vtrxProfileID,jv_vtrx_normalized(2));pump(120);
     wheel(-WHEEL_DELTA);CHECK(plugin->control(voice::Vtrx)==jv_vtrx_normalized(1));
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(x,y));
     SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(x,y));pump(100);
     CHECK(plugin->control(voice::Vtrx)==voice::controlDefaults[voice::Vtrx] && IsWindowVisible(edit));
     wheel(-WHEEL_DELTA);CHECK(plugin->control(voice::Vtrx)==0);
    }
    {auto area=voice::layout::voiceLamps[3].hit;int x=int(area.x+area.width/2),y=int(area.y+area.height/2);
     for(double expected:{1.0,.5,0.0}){
         SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
         SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
         CHECK(plugin->control(voice::ExtInput)==expected && secondPlugin->control(voice::ExtInput)==0);
     }}
    // All musical mode buttons remain interactive in MIDI CH2 mode.
    {plugin->setParamNormalized(voice::controlID(voice::ExtInput),.5);
     auto clickLamp=[&](int index){auto area=voice::layout::voiceLamps[index].hit;
       int x=int(area.x+area.width/2),y=int(area.y+area.height/2);
       SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);};
     clickLamp(4);CHECK(plugin->control(voice::Unison)==1);
     clickLamp(5);CHECK(plugin->control(voice::Sub)==1);
     clickLamp(7);CHECK(plugin->control(voice::Legato)==1);
     clickLamp(7);CHECK(plugin->control(voice::Legato)==0);
     clickLamp(6);CHECK(plugin->control(voice::Mono)==1);
     clickLamp(1);CHECK(plugin->control(voice::Chords)==.5);
     plugin->setParamNormalized(voice::controlID(voice::ExtInput),0);
     for(int i:{voice::Unison,voice::Unison2,voice::Unison3,voice::Sub,voice::Mono,voice::Chords})plugin->setParamNormalized(voice::controlID(i),0);}
    auto chords=voice::layout::voiceLamps[1].hit;int cx=int(chords.x+chords.width/2),cy=int(chords.y+chords.height/2);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(cx,cy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(cx,cy));pump(50);
    CHECK(plugin->control(voice::Chords)==.5 && secondPlugin->control(voice::Chords)==0);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(cx,cy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(cx,cy));pump(50);
    CHECK(plugin->control(voice::Chords)==1);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(cx,cy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(cx,cy));pump(50);
    CHECK(plugin->control(voice::Chords)==0);
    plugin->setParamNormalized(voice::firstControlID+voice::Velo,1);
    auto init=voice::layout::initHit;int ix=int(init.x+init.width/2),iy=int(init.y+init.height/2);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ix,iy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ix,iy));pump(50);
    wchar_t afterInit[256]{};GetWindowTextW(edit,afterInit,256);
    CHECK(plugin->control(voice::Velo)==0 && std::wstring(afterInit)==initial);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ix,iy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ix,iy));pump(50);
    CHECK(plugin->control(voice::Velo)==1);
    // Right click and Shift+click both restore the pre-INIT state.
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ix,iy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ix,iy));pump(50);
    CHECK(plugin->control(voice::Velo)==0);
    SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(ix,iy));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(ix,iy));pump(50);
    CHECK(plugin->control(voice::Velo)==1);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ix,iy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ix,iy));pump(50);
    CHECK(plugin->control(voice::Velo)==0);
    {BYTE oldKeys[256]{},shiftKeys[256]{};CHECK(GetKeyboardState(oldKeys));std::memcpy(shiftKeys,oldKeys,sizeof oldKeys);shiftKeys[VK_SHIFT]|=0x80;CHECK(SetKeyboardState(shiftKeys));
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON|MK_SHIFT,MAKELPARAM(ix,iy));SendMessageW(panel,WM_LBUTTONUP,MK_SHIFT,MAKELPARAM(ix,iy));CHECK(SetKeyboardState(oldKeys));pump(50);}
    CHECK(plugin->control(voice::Velo)==1);
    SetWindowPos(parent,nullptr,-420,0,0,0,SWP_NOSIZE|SWP_NOZORDER);pump(100);captureEditor(panel,"vstgui-editor-preview-right.bmp");
    SetWindowPos(parent,nullptr,0,0,0,0,SWP_NOSIZE|SWP_NOZORDER);pump(100);
    SetFocus(edit);pump(50);CHECK(GetFocus()==edit);
    {auto carrier=voice::layout::knobRect(0,0);int cx=int(carrier.x+carrier.width/2),cy=int(carrier.y+36);
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(cx,cy));SendMessageW(panel,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(cx,cy-30));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(cx,cy-30));pump(50);
     CHECK(plugin->control(voice::Carrier)>0);
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(cx,cy));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(cx,cy));pump(50);
     CHECK(plugin->control(voice::Carrier)==0);
     auto divide=voice::layout::knobRect(0,1);int dx=int(divide.x+divide.width/2),dy=int(divide.y+36);
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(dx,dy));SendMessageW(panel,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(dx,dy-30));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(dx,dy-30));pump(50);
     CHECK(plugin->control(voice::Divide)>.5);
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(dx,dy));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(dx,dy));pump(50);
     CHECK(plugin->control(voice::Divide)==.5);}
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(100);
    CHECK(!IsWindowVisible(edit));
    {
        auto hit=voice::layout::oldAttackSv02Hit;
        LPARAM pos=MAKELPARAM(int(hit.x+hit.width/2),int(hit.y+hit.height/2));
        for(int enabled : {1,0}) {
            SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,pos);
            SendMessageW(panel,WM_LBUTTONUP,0,pos);
            pump(50);
            CHECK(plugin->getParamNormalized(voice::oldAttackSv02ID)==enabled);
        }
        double previous=plugin->control(voice::Vtrx);
        for (int profile : {JV_VTRX_VT06, JV_VTRX_VT06HF, JV_VTRX_SV02}) {
            plugin->setParamNormalized(voice::vtrxProfileID,jv_vtrx_normalized(profile));
            pump(50);
            for(int id : {voice::Wire,voice::Tick}) {
                plugin->setParamNormalized(voice::controlID(id),0);
                auto r=voice::layout::colourKnobRect(id);
                int x=int(r.x+r.width/2),y=int(r.y+32);
                SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
                SendMessageW(panel,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,y-40));
                SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y-40));
                CHECK((plugin->control(id)>0) == (id==voice::Wire || profile==JV_VTRX_SV02));
            }
        }
        plugin->setParamNormalized(voice::vtrxProfileID,previous);
    }
    {auto amount=voice::layout::matrixAmount(0);int x=int(amount.x+amount.width/2),y=int(amount.y+15);
     CHECK(plugin->setParamNormalized(voice::modParamBase+2,.9)==Steinberg::kResultOk);
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(plugin->modControl(2)==.5);
     CHECK(plugin->setParamNormalized(voice::modParamBase+2,.2)==Steinberg::kResultOk);
     SendMessageW(panel,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(plugin->modControl(2)==.5);}
    CHECK(plugin->modControl(25)<.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(645,70));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(645,70));pump(50);
    CHECK(plugin->modControl(25)>=.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(645,70));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(645,70));pump(50);
    CHECK(plugin->modControl(25)<.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(915,70));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(915,70));pump(50);
    CHECK(plugin->modControl(30)>=.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(915,70));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(915,70));pump(50);
    CHECK(plugin->modControl(30)<.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(650,44));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(650,44));pump(50);
    CHECK(plugin->modControl(voice::lfoRestartBase)==1);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(650,44));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(650,44));pump(50);
    CHECK(plugin->modControl(voice::lfoRestartBase)==0);
    auto keytrack=voice::layout::lfoKeyTrack(),audio=voice::layout::lfoAudio();
    int kx=int(keytrack.x+keytrack.width/2),ky=int(keytrack.y+keytrack.height/2);
    int ax=int(audio.x+audio.width/2),ay=int(audio.y+audio.height/2);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(kx,ky));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(kx,ky));pump(50);
    CHECK(plugin->modControl(voice::lfo3KeyTrack)==0);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ax,ay));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ax,ay));pump(50);
    CHECK(plugin->modControl(voice::lfo3AudioRate)==1);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(kx,ky));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(kx,ky));pump(50);
    CHECK(plugin->modControl(voice::lfo3KeyTrack)==1);
    firstHandler->begins=firstHandler->updates=firstHandler->ends=0;
    captureEditor(panel,"vstgui-mod-preview.bmp");
    SetWindowPos(parent,nullptr,-420,0,0,0,SWP_NOSIZE|SWP_NOZORDER);pump(100);captureEditor(panel,"vstgui-mod-preview-right.bmp");
    SetWindowPos(parent,nullptr,0,0,0,0,SWP_NOSIZE|SWP_NOZORDER);pump(100);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(100);
    CHECK(IsWindowVisible(edit) && IsWindowVisible(lanes));
    checkGrid(edit,edit,160);SetFocus(edit);pump(50);checkGrid(edit,edit,160);SetFocus(panel);pump(50);
    // Left-clicking blank space stays on the current page; navigation and
    // right-clicking the background still switch in either direction.
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(720,60));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(720,60));pump(50);
    CHECK(IsWindowVisible(edit));
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(50);
    CHECK(!IsWindowVisible(edit));
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(450,610));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(450,610));pump(50);
    CHECK(!IsWindowVisible(edit));
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(50);
    CHECK(IsWindowVisible(edit));
    SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(720,60));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(720,60));pump(50);
    CHECK(!IsWindowVisible(edit));
    SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(450,610));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(450,610));pump(50);
    CHECK(IsWindowVisible(edit));
    auto knob=voice::layout::knobRect(1,0);int x=int(knob.x+knob.width/2),y=int(knob.y+36);
    double before=plugin->control(voice::Shift);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
    SendMessageW(panel,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,y-30));
    SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y-30));pump(100);
    CHECK(plugin->control(voice::Shift)>before);
    CHECK(secondPlugin->control(voice::Shift)==before);
    CHECK(firstHandler->begins==1 && firstHandler->updates>0 && firstHandler->ends==1 && secondHandler->updates==0);
    double afterDrag=plugin->control(voice::Shift);
    SendMessageW(panel,WM_KEYDOWN,VK_UP,0);pump(50);
    CHECK(plugin->control(voice::Shift)>afterDrag && secondHandler->updates==0);
    SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(x,y));pump(50);
    CHECK(std::abs(plugin->control(voice::Shift)-voice::controlDefaults[voice::Shift])<1e-9);
    CHECK(secondPlugin->control(voice::Shift)==before && IsWindowVisible(edit));
    auto speech=voice::layout::knobRect(1,1);int sx=int(speech.x+speech.width/2),sy=int(speech.y+36);
    CHECK(std::abs(voice::knobPosition(voice::SpeechRate,plugin->control(voice::SpeechRate))-.5)<1e-9);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(sx,sy));
    SendMessageW(panel,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(sx,sy-40));
    SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(sx,sy-40));pump(50);
    CHECK(voice::displayPlainControl(voice::SpeechRate,plugin->control(voice::SpeechRate))<100);
    SendMessageW(panel,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(sx,sy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(sx,sy));pump(50);
    CHECK(std::abs(voice::knobPosition(voice::SpeechRate,plugin->control(voice::SpeechRate))-.5)<1e-9);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON|MK_SHIFT,MAKELPARAM(sx,sy));
    SendMessageW(panel,WM_MOUSEMOVE,MK_LBUTTON|MK_SHIFT,MAKELPARAM(sx,sy+4));
    SendMessageW(panel,WM_LBUTTONUP,MK_SHIFT,MAKELPARAM(sx,sy+4));pump(50);
    CHECK(std::abs(voice::plainControl(voice::SpeechRate,plugin->control(voice::SpeechRate))-101)<1e-9);
    auto unison=voice::layout::voiceLamps[4].hit;int ux=int(unison.x+unison.width/2),uy=int(unison.y+unison.height/2);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));
    SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(100);
    CHECK(plugin->control(voice::Unison)>=.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));
    SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(100);
    CHECK(plugin->control(voice::Unison)>=.5 && plugin->control(voice::Unison2)>=.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));
    SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(100);
    CHECK(plugin->control(voice::Unison)>=.5 && plugin->control(voice::Unison3)>=.5);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));
    SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(100);
    CHECK(plugin->control(voice::UnisonModels)==1);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));
    SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(100);
    CHECK(plugin->control(voice::Unison)<.5 && plugin->control(voice::Unison2)<.5 && plugin->control(voice::UnisonModels)<.5);
    // Ext Input grays out Unison and Sub and ignores both mouse buttons,
    // while retaining their stored settings for the internal voice.
    {auto sub=voice::layout::voiceLamps[5].hit;int x=int(sub.x+sub.width/2),y=int(sub.y+sub.height/2);
     plugin->setParamNormalized(voice::firstControlID+voice::Unison,1);
     plugin->setParamNormalized(voice::firstControlID+voice::Unison2,1);
     plugin->setParamNormalized(voice::firstControlID+voice::Sub,1);
     plugin->setParamNormalized(voice::firstControlID+voice::ExtInput,1);pump(100);
     captureEditor(panel,"vstgui-ext-input-preview.bmp");
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(ux,uy));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(ux,uy));
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(plugin->control(voice::Unison)==1 && plugin->control(voice::Unison2)==1 && plugin->control(voice::Sub)==1 && IsWindowVisible(edit));
     plugin->setParamNormalized(voice::firstControlID+voice::ExtInput,0);pump(100);
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(50);
     CHECK(plugin->control(voice::Unison3)==1);
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(50);
     CHECK(plugin->control(voice::UnisonModels)==1);
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ux,uy));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(ux,uy));pump(50);
     CHECK(plugin->control(voice::Unison)==0 && plugin->control(voice::Unison2)==0 && plugin->control(voice::Sub)==1);
     plugin->setParamNormalized(voice::firstControlID+voice::Sub,0);}
    // Bloom remains editable in Mono + Unison.
    {auto bloom=voice::layout::knobRect(3,1);int bx=int(bloom.x+bloom.width/2),by=int(bloom.y+36);
     plugin->setParamNormalized(voice::firstControlID+voice::Bloom,.4);
     plugin->setParamNormalized(voice::firstControlID+voice::Mono,1);
     plugin->setParamNormalized(voice::firstControlID+voice::Unison,1);
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(bx,by));
     SendMessageW(panel,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(bx,by-30));
     SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(bx,by-30));
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(bx,by));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(bx,by));pump(50);
     CHECK(plugin->control(voice::Bloom)==voice::controlDefaults[voice::Bloom] && IsWindowVisible(edit));
     plugin->setParamNormalized(voice::firstControlID+voice::Mono,0);
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(bx,by));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(bx,by));pump(50);
     CHECK(plugin->control(voice::Bloom)==voice::controlDefaults[voice::Bloom]);
     plugin->setParamNormalized(voice::firstControlID+voice::Unison,0);}
    // The display and native edit must use the same horizontal viewport.
    std::wstring longLine(96,L' ');longLine+=L"WWWWWWWW";
    SetWindowTextW(edit,longLine.c_str());SetFocus(edit);pump(50);
    SendMessageW(edit,EM_SETSEL,WPARAM(longLine.size()),LPARAM(longLine.size()));SendMessageW(edit,EM_SCROLLCARET,0,0);pump(50);
    auto wordX=[&](){return int(static_cast<short>(LOWORD(SendMessageW(edit,EM_POSFROMCHAR,WPARAM(96),0))));};
    int beforeScroll=wordX();SendMessageW(edit,WM_MOUSEHWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);pump(50);
    int leftScroll=wordX();CHECK(leftScroll>beforeScroll);
    SendMessageW(edit,WM_MOUSEHWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);pump(50);CHECK(wordX()<leftScroll);
    SetFocus(panel);pump(50);RECT editFormat{};SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&editFormat));
    CHECK(wordX()>=editFormat.left && wordX()+8<editFormat.right);
    CHECK(editHasInkAt(edit,wordX(),editFormat.top,8,14));
    // The text must receive mouse events directly, without an overlay on top.
    RECT editBounds{};GetWindowRect(edit,&editBounds);POINT hit{editBounds.left+16,editBounds.top+8};ScreenToClient(panel,&hit);
    CHECK(ChildWindowFromPointEx(panel,hit,CWP_SKIPINVISIBLE|CWP_SKIPTRANSPARENT)==edit);
    // Double-clicking in the native editor selects the word (Windows may also
    // include an adjacent space as part of its normal word selection).
    SetWindowTextW(edit,L"alpha beta gamma");SendMessageW(edit,EM_SETSEL,0,0);SendMessageW(edit,EM_SCROLLCARET,0,0);SetFocus(panel);pump(50);
    LRESULT betaPosition=SendMessageW(edit,EM_POSFROMCHAR,8,0);
    int betaX=static_cast<short>(LOWORD(betaPosition)),betaY=static_cast<short>(HIWORD(betaPosition))+5;
    LPARAM betaPoint=MAKELPARAM(betaX,betaY);
    SetFocus(edit);
    SendMessageW(edit,WM_LBUTTONDOWN,MK_LBUTTON,betaPoint);SendMessageW(edit,WM_LBUTTONUP,0,betaPoint);
    SendMessageW(edit,WM_LBUTTONDBLCLK,MK_LBUTTON,betaPoint);SendMessageW(edit,WM_LBUTTONUP,0,betaPoint);pump(50);
    DWORD selectionStart=0,selectionEnd=0;SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&selectionStart),reinterpret_cast<LPARAM>(&selectionEnd));
    if(!(selectionStart>=5 && selectionStart<=6 && selectionEnd>=10 && selectionEnd<=11))std::fprintf(stderr,"double click selected %lu..%lu\n",selectionStart,selectionEnd);
    CHECK(selectionStart>=5 && selectionStart<=6 && selectionEnd>=10 && selectionEnd<=11);
    SendMessageW(edit,WM_CLEAR,0,0);pump(50);
    {auto doc=voice::document(*snapshotOnHeap(plugin));CHECK(doc=="alpha  gamma" || doc=="alpha gamma");}
    // Ctrl+A must select the complete document, including all populated lines.
    SetWindowTextW(edit,L"one two\r\nthree four");SetFocus(edit);
    BYTE keyboard[256]{},withControl[256]{};CHECK(GetKeyboardState(keyboard));std::memcpy(withControl,keyboard,sizeof keyboard);
    withControl[VK_CONTROL]|=0x80;CHECK(SetKeyboardState(withControl));
    SendMessageW(edit,WM_KEYDOWN,'A',0);SendMessageW(edit,WM_KEYUP,'A',0);CHECK(SetKeyboardState(keyboard));pump(50);
    selectionStart=selectionEnd=0;SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&selectionStart),reinterpret_cast<LPARAM>(&selectionEnd));
    CHECK(selectionStart==0 && selectionEnd==GetWindowTextLengthW(edit));
    SendMessageW(edit,WM_CLEAR,0,0);pump(50);CHECK(voice::document(*snapshotOnHeap(plugin)).empty());
    // All 12 lines remain reachable by scrolling, including after changing pages.
    SetWindowTextW(edit,L"line 01\r\nline 02\r\nline 03\r\nline 04\r\nline 05\r\nline 06\r\nline 07\r\nline 08\r\nline 09\r\nline 10\r\nline 11\r\nline 12");
    SetFocus(edit);pump(50);SendMessageW(edit,WM_VSCROLL,SB_BOTTOM,0);pump(100);
    LRESULT firstVisible=SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0);CHECK(firstVisible>0);
    LRESULT lastStart=SendMessageW(edit,EM_LINEINDEX,11,0);CHECK(lastStart>=0);
    LRESULT lastPos=SendMessageW(edit,EM_POSFROMCHAR,WPARAM(lastStart),0);
    RECT textClient{};GetClientRect(edit,&textClient);int lastY=static_cast<short>(HIWORD(lastPos));
    CHECK(lastY>=0 && lastY<textClient.bottom);
    SetFocus(panel);pump(50);CHECK(SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0)==firstVisible);
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(50);
    CHECK(!IsWindowVisible(edit));
    SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(870,634));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(870,634));pump(50);
    CHECK(IsWindowVisible(edit));CHECK(SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0)==firstVisible);
    SendMessageW(edit,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);pump(100);
    CHECK(SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0)<firstVisible);
    SetWindowTextW(edit,L"Привет\r\nвторая строка");
    CHECK(voice::document(*snapshotOnHeap(plugin))==u8"Привет\nвторая строка");
    CHECK(voice::document(*snapshotOnHeap(secondPlugin))=="eins zwei drei vier fuenf sechs sieben acht");
    // LOCK belongs to the instance, toggles without locking the text editor, and does not switch pages.
    {auto lock=voice::layout::lockButton;int x=int(lock.x+lock.width/2),y=int(lock.y+lock.height/2);
     CHECK(!plugin->lyricsLocked() && !secondPlugin->lyricsLocked());
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(plugin->lyricsLocked() && !secondPlugin->lyricsLocked() && IsWindowVisible(edit));
     SetWindowTextW(edit,L"Привет\r\nвторая строка");pump(50);
     CHECK(voice::document(*snapshotOnHeap(plugin))==u8"Привет\nвторая строка");
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(!plugin->lyricsLocked());}
    // CLEAR twice quickly restores; right click and Shift+CLEAR restore too.
    {auto clear=voice::layout::clearButton;int x=int(clear.x+clear.width/2),y=int(clear.y+clear.height/2);
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(voice::document(*snapshotOnHeap(plugin)).empty());
     SendMessageW(panel,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(voice::document(*snapshotOnHeap(plugin))==u8"Привет\nвторая строка");
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(voice::document(*snapshotOnHeap(plugin)).empty());
     SendMessageW(panel,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_RBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(voice::document(*snapshotOnHeap(plugin))==u8"Привет\nвторая строка");
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(50);
     CHECK(voice::document(*snapshotOnHeap(plugin)).empty());
     {
        const int model=plugin->currentModel();
        CHECK(plugin->setDocument("a",model));pump(120);
        SendMessageW(edit,EM_SETSEL,1,1);
        std::wstring pasted;
        for(int row=1;row<20;++row)pasted+=L"\r\n"+std::wstring(600,L'x');
        SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(pasted.c_str()));
        CHECK(SendMessageW(edit,EM_GETLINECOUNT,0,0)==voice::lineCount);
        std::string expected="a";
        for(int row=1;row<voice::lineCount;++row)expected+="\n"+std::string(voice::maxCharacters,'x');
        CHECK(plugin->displayedDocument(model)==expected);
        DWORD begin=0,end=0;
        SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<LPARAM>(&end));
        CHECK(begin==end && end==DWORD(GetWindowTextLengthW(edit)));
        SendMessageW(edit,WM_CHAR,VK_RETURN,0);
        CHECK(SendMessageW(edit,EM_GETLINECOUNT,0,0)==voice::lineCount);
        CHECK(SendMessageW(edit,WM_UNDO,0,0));
        CHECK(plugin->displayedDocument(model)=="a");
    }
    CHECK(view->removed()==Steinberg::kResultOk);CHECK(view->attached(parent,Steinberg::kPlatformTypeHWND)==Steinberg::kResultOk);pump(100);
     edit=nullptr;EnumChildWindows(parent,findEdit,reinterpret_cast<LPARAM>(&edit));CHECK(edit);panel=GetParent(edit);CHECK(panel);
     BYTE oldKeys[256]{},shiftKeys[256]{};CHECK(GetKeyboardState(oldKeys));std::memcpy(shiftKeys,oldKeys,sizeof oldKeys);shiftKeys[VK_SHIFT]|=0x80;CHECK(SetKeyboardState(shiftKeys));
     SendMessageW(panel,WM_LBUTTONDOWN,MK_LBUTTON|MK_SHIFT,MAKELPARAM(x,y));SendMessageW(panel,WM_LBUTTONUP,MK_SHIFT,MAKELPARAM(x,y));CHECK(SetKeyboardState(oldKeys));pump(50);
     CHECK(voice::document(*snapshotOnHeap(plugin))==u8"Привет\nвторая строка");
     CHECK(voice::document(*snapshotOnHeap(secondPlugin))=="eins zwei drei vier fuenf sechs sieben acht");}
    {
        plugin->setParamNormalized(voice::controlID(voice::Vtrx),jv_vtrx_normalized(JV_VTRX_SV01));
        plugin->setLanguage(4);pump(100);
        SetWindowTextW(edit,L"мама\r\nмама");pump(80);
        lanes=FindWindowExW(panel,nullptr,L"STATIC",L"StimmverkLyricsLanes");
        RECT bounds{},format{};GetClientRect(lanes,&bounds);
        SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        const auto pos=MAKELPARAM(bounds.right-6,format.top+4);
        SendMessageW(lanes,WM_MOUSEMOVE,0,pos);
        SendMessageW(lanes,WM_LBUTTONDOWN,MK_LBUTTON,pos);SendMessageW(lanes,WM_LBUTTONUP,0,pos);
        wchar_t content[128]{};GetWindowTextW(edit,content,128);
        CHECK(std::wstring(content).find(L"[PH M A / M A]\r\nмама")==0);
        SetWindowTextW(edit,L"[EH3]\r\nмама");pump(100);
        SendMessageW(lanes,WM_LBUTTONDOWN,MK_LBUTTON,pos);SendMessageW(lanes,WM_LBUTTONUP,0,pos);
        CHECK(plugin->displayedDocument(JV_VTRX_SV01)==u8"[EH3]\nмама");
        SendMessageW(lanes,WM_MOUSELEAVE,0,0);pump(200);
    }
    // Follow an automatic line jump and reveal a word before it reaches the right edge.
    {
        using namespace Steinberg;
        using namespace Steinberg::Vst;
        ShowWindow(secondParent,SW_SHOW);UpdateWindow(secondParent);
        HWND lyrics=nullptr;EnumChildWindows(secondParent,findEdit,reinterpret_cast<LPARAM>(&lyrics));CHECK(lyrics);
        RECT format{};
        SendMessageW(lyrics,EM_GETRECT,0,reinterpret_cast<LPARAM>(&format));
        HDC dc=GetDC(lyrics);CHECK(dc);
        auto font=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(lyrics,WM_GETFONT,0,0)));
        SIZE space{},letter{};
        CHECK(GetTextExtentPoint32W(dc,L" ",1,&space) && GetTextExtentPoint32W(dc,L"a",1,&letter));
        SelectObject(dc,font);ReleaseDC(lyrics,dc);
        const int width=format.right-format.left;
        CHECK(space.cx>0 && width>32*space.cx);
        const unsigned prefix=unsigned(width*15/16/space.cx);
        const int model=secondPlugin->currentModel();
        CHECK(secondPlugin->setDocument("a =12"+std::string(11,'\n')+std::string(prefix,' ')+"a"+std::string(prefix,' ')+"a",model));
        ProcessSetup setup{kRealtime,kSample32,256,48000};CHECK(secondPlugin->setupProcessing(setup)==kResultOk);
        CHECK(secondPlugin->setActive(true)==kResultOk && secondPlugin->setProcessing(true)==kResultOk);
        float left[256]{},right[256]{};float* channels[]={left,right};AudioBusBuffers output{};
        output.numChannels=2;output.channelBuffers32=channels;EventList events;
        ProcessData data{};data.numSamples=256;data.numOutputs=1;data.outputs=&output;
        data.symbolicSampleSize=kSample32;data.inputEvents=&events;
        auto render=[&]{CHECK(secondPlugin->process(data)==kResultOk);events.clear();};
        auto play=[&](int id){Event note{};note.type=Event::kNoteOnEvent;note.noteOn.pitch=60;
            note.noteOn.velocity=.8f;note.noteOn.noteId=id;events.addEvent(note);render();};
        pump(150);SetFocus(lyrics);SendMessageW(lyrics,EM_SETSEL,1,2);
        play(1);pump(120);
        CHECK(SendMessageW(lyrics,EM_GETFIRSTVISIBLELINE,0,0)==0);
        CHECK(short(LOWORD(SendMessageW(lyrics,EM_POSFROMCHAR,0,0)))==format.left);
        for(int i=0;i<15;++i)render();
        Event off{};off.type=Event::kNoteOffEvent;off.noteOff.pitch=60;off.noteOff.noteId=1;
        events.addEvent(off);render();pump(120);
        CHECK(secondPlugin->currentLine()==11 && SendMessageW(lyrics,EM_GETFIRSTVISIBLELINE,0,0)>0);
        const auto wordIndex=SendMessageW(lyrics,EM_LINEINDEX,11,0)+prefix;
        auto wordX=[&]{return short(LOWORD(SendMessageW(lyrics,EM_POSFROMCHAR,wordIndex,0)));};
        const int before=wordX();
        CHECK(before>format.right-width/8 && before+letter.cx<format.right);
        play(2);pump(120);
        CHECK(voice::wordFirst(secondPlugin->currentWord())==prefix);
        CHECK(wordX()<before && wordX()>=format.left && playingWordPixels(lyrics)>0);
        CHECK(!(GetWindowLongW(lyrics,GWL_STYLE)&WS_HSCROLL));
        DWORD first=0,last=0;
        SendMessageW(lyrics,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
        CHECK(GetFocus()==lyrics && first==1 && last==2);
        CHECK(secondPlugin->setProcessing(false)==kResultOk && secondPlugin->setActive(false)==kResultOk);
    }
    {
        const int model=plugin->currentModel();
        CHECK(plugin->setDocument("a",model));pump(120);
        SendMessageW(edit,EM_SETSEL,1,1);
        std::wstring pasted;
        for(int row=1;row<20;++row)pasted+=L"\r\n"+std::wstring(600,L'x');
        SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(pasted.c_str()));
        CHECK(SendMessageW(edit,EM_GETLINECOUNT,0,0)==voice::lineCount);
        std::string expected="a";
        for(int row=1;row<voice::lineCount;++row)expected+="\n"+std::string(voice::maxCharacters,'x');
        CHECK(plugin->displayedDocument(model)==expected);
        DWORD begin=0,end=0;
        SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<LPARAM>(&end));
        CHECK(begin==end && end==DWORD(GetWindowTextLengthW(edit)));
        SendMessageW(edit,WM_CHAR,VK_RETURN,0);
        CHECK(SendMessageW(edit,EM_GETLINECOUNT,0,0)==voice::lineCount);
        CHECK(SendMessageW(edit,WM_UNDO,0,0));
        CHECK(plugin->displayedDocument(model)=="a");
    }
    CHECK(view->removed()==Steinberg::kResultOk);view->release();DestroyWindow(parent);
    CHECK(secondView->removed()==Steinberg::kResultOk);secondView->release();DestroyWindow(secondParent);
    secondPlugin->terminate();secondPlugin->release();
    plugin->terminate();plugin->release();firstHandler->release();secondHandler->release();CHECK(DeinitModule());
}
#else
int main(){return 0;}
#endif
