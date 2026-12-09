/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "EditorSurface.h"
#include "EditorText.h"
#include "ModulationParameters.h"
#include "vstgui/lib/controls/icontrollistener.h"
#include "vstgui/lib/controls/ioptionmenulistener.h"
#include "public.sdk/source/common/pluginview.h"
#include <array>
#ifdef _WIN32
#include <windows.h>
#endif
namespace VSTGUI {class CFrame;class COptionMenu;class CVSTGUITimer;}
namespace voice {
class Plugin;
class EditorVstGui final : public Steinberg::CPluginView, public EditorHost, public VSTGUI::IControlListener, public VSTGUI::OptionMenuListenerAdapter {
public:
    explicit EditorVstGui(Plugin&);
    ~EditorVstGui() override;
    Steinberg::tresult PLUGIN_API isPlatformTypeSupported(Steinberg::FIDString type) override;
    Steinberg::tresult PLUGIN_API attached(void* parent,Steinberg::FIDString type) override;
    Steinberg::tresult PLUGIN_API removed() override;
    double editorValue(int control) const override;
    void editorBegin(int control) override;
    void editorSet(int control,double value) override;
    void editorEnd(int control) override;
    void editorAction(int action) override;
    double editorModValue(int control) const override;
    void editorModBegin(int control) override;
    void editorModSet(int control,double value) override;
    void editorModEnd(int control) override;
    double editorInitLevel() const override;
    bool editorOldAttackSv02() const override;
    bool editorLyricsLocked() const override;
    void valueChanged(VSTGUI::CControl* control) override;
    void onOptionMenuPrePopup(VSTGUI::COptionMenu* menu) override;
    void onOptionMenuPostPopup(VSTGUI::COptionMenu* menu) override;
private:
    void refresh();
    void textChanged(int replacedRow=-1);
    Plugin& owner;
    VSTGUI::CFrame* frame=nullptr;
    EditorSurface* surface=nullptr;
    VSTGUI::CVSTGUITimer* timer=nullptr;
    std::array<VSTGUI::COptionMenu*,5> menus{};
    std::array<VSTGUI::COptionMenu*,19> modMenus{};
    std::array<bool,19> modMenuOpen{};
    bool modPage=false;
    std::array<bool,5> menuOpen{};
    std::array<double,controlCount> last{};
    std::array<double,modParamCount> lastMod{};
    uint32_t seenRevision=0;
    uint64_t seenWord=~uint64_t{0};
    bool invalidDraft=false,conversionFailed=false;
    bool initWasLit=false, voiceReady=false;
    bool lockWasEnabled=false, oldAttackWasEnabled=false;
    int languageIndex=4,displayModel=-1;
    std::array<std::string,JV_VTRX_COUNT> drafts{},draftErrors{};
    std::unique_ptr<EditorText> text;
    std::string lastText;
};
}
