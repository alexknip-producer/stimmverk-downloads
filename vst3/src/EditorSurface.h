/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "EditorLayout.h"
#include <string>
#include "vstgui/lib/cview.h"

namespace voice {
// UI-thread bridge; never called from audio processing.
class EditorHost {
public:
    virtual ~EditorHost() = default;
    virtual double editorValue(int control) const = 0;
    virtual void editorBegin(int control) = 0;
    virtual void editorSet(int control, double value) = 0;
    virtual void editorEnd(int control) = 0;
    virtual void editorAction(int action) = 0;
    virtual double editorModValue(int control) const = 0;
    virtual void editorModBegin(int control) = 0;
    virtual void editorModSet(int control,double value) = 0;
    virtual void editorModEnd(int control) = 0;
    virtual double editorInitLevel() const = 0;
    virtual bool editorOldAttackSv02() const = 0;
    virtual bool editorLyricsLocked() const = 0;
};
enum EditorAction { PreviousLine, NextLine, ResetLine, ToggleModPage, InitPreset, RestoreInit, ClearText, RestoreText, ToggleLyricsLock, ToggleOldAttackSv02, LoadVoiceData, LocateVoiceData, VoiceDataSetup };
class EditorSurface final : public VSTGUI::CView {
public:
    explicit EditorSurface(EditorHost& host);
    ~EditorSurface() noexcept override;
    void draw(VSTGUI::CDrawContext* context) override;
    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint& point,const VSTGUI::CButtonState& buttons) override;
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint& point,const VSTGUI::CButtonState& buttons) override;
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint& point,const VSTGUI::CButtonState& buttons) override;
    VSTGUI::CMouseEventResult onMouseCancel() override;
    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint&,const VSTGUI::CButtonState&) override;
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent& event) override;
    void onKeyboardEvent(VSTGUI::KeyboardEvent& event) override;
    void voiceDataError(int model,const char* error) { errorModel=model; loadError=error ? error : ""; invalid(); }
    void setTextError(bool failed,const std::string& detail={}) {
        const char* message=!failed ? "" : detail.empty() ? "Check phonemes or text limits (12 lines, 512 characters per text line)." : detail.c_str();
        if(textError!=message){textError=message;invalid();}
    }
    void setModPage(bool enabled) {modPage=enabled;hoverColour=-1;invalid();}
private:
    EditorHost& host;
    int dragControl=-1;
    int pressedAction=-1;
    int hoverColour=-1;
    int focusedControl=-1,focusedMod=-1;
    double dragOrigin=0,dragValue=0;
    int errorModel=-1;
    std::string textError,loadError;
    bool modPage=false,dragMod=false,fineDrag=false;
};
}
