/* SPDX-License-Identifier: GPL-3.0-only */
// Included inside namespace voice after Plugin is defined.
namespace {
class EditorMenu final : public VSTGUI::COptionMenu {
public:
    using COptionMenu::COptionMenu;
    bool dark=false;
    int destination=-1;
    std::function<void()> resetToDefault;
    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint& point,const VSTGUI::CButtonState& buttons)override {
        if(buttons.isRightButton() && resetToDefault){resetToDefault();return VSTGUI::kMouseEventHandled;}
        return COptionMenu::onMouseDown(point,buttons);
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent& event) override {
        int tag = getTag();
        if ((tag != 0 && tag != 2 && tag != 3 && tag != 4 && tag != 5) || event.deltaY == 0) {
            COptionMenu::onMouseWheelEvent(event);
            return;
        }
        int current = getCurrentIndex();
        int next = std::clamp(current + (event.deltaY > 0 ? 1 : -1), 0, getNbEntries() - 1);
        if (next != current && setCurrent(next)) {
            if (auto* listener = getListener()) listener->valueChanged(this);
            invalid();
        }
        event.consumed = true;
    }
    void draw(VSTGUI::CDrawContext* context)override {
        if(destination>=0){drawBack(context);drawPlatformText(context,modDestinationNames[destination]);setDirty(false);}
        else COptionMenu::draw(context);
        auto r=getViewSize();double x=r.right-11,y=(r.top+r.bottom)*.5;
        context->setFillColor(dark?VSTGUI::CColor{180,206,221}:VSTGUI::CColor{20,30,40});
        context->drawPolygon({{x-4,y-2},{x+4,y-2},{x,y+3}},VSTGUI::kDrawFilled);
    }
};
}
EditorVstGui::EditorVstGui(Plugin& p):owner(p){rect={0,0,layout::width,layout::height};last.fill(-1);lastMod.fill(-1);owner.addRef();}
EditorVstGui::~EditorVstGui(){removed();owner.release();}
tresult PLUGIN_API EditorVstGui::isPlatformTypeSupported(FIDString type){
#if defined(_WIN32)
    return type && !std::strcmp(type,kPlatformTypeHWND)?kResultTrue:kResultFalse;
#elif defined(__APPLE__)
    return type && !std::strcmp(type,kPlatformTypeNSView)?kResultTrue:kResultFalse;
#else
    return kResultFalse;
#endif
}
tresult PLUGIN_API EditorVstGui::attached(void* parent,FIDString type) {
    if(!parent||frame||isPlatformTypeSupported(type)!=kResultTrue)return kResultFalse;
    frame=new VSTGUI::CFrame({0,0,layout::width,layout::height},nullptr);
    surface=new EditorSurface(*this);frame->addView(surface);
    // All combo boxes share the same styling and layout rectangles.
    auto makeCombo=[&](int tag,layout::Rect bounds) {
        auto* m=new EditorMenu({bounds.x,bounds.y,bounds.x+bounds.width,bounds.y+bounds.height},this,tag);
        m->resetToDefault=[this,tag]{
            if(tag==0)owner.setLanguage(5);
            else if(tag==2 || tag==3 || tag==4){int id=tag==2 ? PitchBendRange:tag==3 ? GlideDirection:Vtrx;owner.gestureBegin(id);owner.gestureValue(id,controlDefaults[id]);owner.gestureEnd(id);}
            else if(tag>=10 && tag<29){int idx=tag-10,param=idx<16 ? (idx/2)*3+idx%2:lfoBase(idx-16)+2;
                owner.modGestureBegin(param);owner.modGestureValue(param,modDefault(param));owner.modGestureEnd(param);}
            refresh();surface->invalid();
        };
        m->dark=true;
        m->setBackColor(m->dark?VSTGUI::CColor{10,27,42}:VSTGUI::CColor{210,214,218});
        m->setFontColor(m->dark?VSTGUI::CColor{226,234,239}:VSTGUI::CColor{15,25,35});
        m->setFrameColor(m->dark?VSTGUI::CColor{72,101,124}:VSTGUI::CColor{210,214,218});
        m->setFont(VSTGUI::kNormalFont);m->registerOptionMenuListener(this);frame->addView(m);return m;
    };
    auto addMenu=[&](int tag,layout::Rect bounds){auto* m=makeCombo(tag,bounds);menus[size_t(tag)]=m;return m;};
    auto* language=addMenu(0,layout::languageMenu);
    for(int id:menuLanguages)language->addEntry(languageNames[id-1]);
    auto* bend=addMenu(2,layout::bendMenu);for(int i=1;i<=13;++i)bend->addEntry(("+/- "+std::to_string(i==13 ? 24:i)).c_str());
    auto* direction=addMenu(3,layout::directionMenu);for(auto* name:{"Both","Up","Down"})direction->addEntry(name);
    auto* model=addMenu(4,layout::modelMenu);
    for(int i=0;i<JV_VTRX_COUNT;++i)model->addEntry(i==0 ? "VOICE":vtrxProfileNames[i]);
    for(int i=0;i<19;++i){
        layout::Rect bounds=i<16 ? layout::matrixMenu(i/2,i%2!=0):layout::lfoWaveMenu(i-16);
        auto* m=makeCombo(10+i,bounds);
        if(i<16){if(i%2){
            m->destination=0;m->addEntry(new VSTGUI::CMenuItem(modDestinationNames[0],0));
            for(const auto& group:modDestinationGroups){
                auto* sub=new VSTGUI::COptionMenu;
                for(int index=group.first;index<group.first+group.count;++index)sub->addEntry(new VSTGUI::CMenuItem(modDestinationNames[index],index));
                m->addEntry(sub,group.name);sub->forget();
            }
            m->addSeparator();for(int index=modPitchIndex;index<modDestinationCount;++index)m->addEntry(new VSTGUI::CMenuItem(modDestinationNames[index],index));
        }else{for(auto* name:modSourceNames)m->addEntry(name);}}
        else for(auto* name:modWaveNames)m->addEntry(name);
        m->setVisible(false);modMenus[size_t(i)]=m;
    }
#if defined(_WIN32)
    constexpr auto platform=VSTGUI::PlatformType::kHWND;
#else
    constexpr auto platform=VSTGUI::PlatformType::kNSView;
#endif
    if(!frame->open(parent,platform)){frame->forget();frame=nullptr;surface=nullptr;return kResultFalse;}
    text=createEditorText(frame->getPlatformFrame()->getPlatformRepresentation(),layout::lyrics);
    if(!text || !text->valid()){text.reset();frame->close();frame=nullptr;surface=nullptr;return kResultFalse;}
    text->phonemeRowFlags=[this]{return owner.phonemeRowFlags(displayModel);};
    text->setChangeCallback([this](int row){textChanged(row);});
    text->setConvertCallback([this](int row){
        refresh();
        if(invalidDraft)return;
        draftErrors[displayModel].clear();
        conversionFailed=!owner.convertLine(row,displayModel);
        if(conversionFailed){surface->setTextError(true);return;}
        auto updated=owner.displayedDocument(displayModel);
        if(updated!=lastText) {
            text->showConvertedRow(row,updated);
            lastText=std::move(updated);seenWord=~uint64_t{0};
        }
        surface->setTextError(false);
    });
    text->setLineClickCallback([this](int line){
        if(line<0 || line>=lineCount || line==owner.currentLine())return;
        owner.pick(line);text->setActiveLine(line);
    });
    refresh();timer=new VSTGUI::CVSTGUITimer([this](VSTGUI::CVSTGUITimer*){refresh();},80,true);
    return CPluginView::attached(parent,type);
}
tresult PLUGIN_API EditorVstGui::removed(){
    if(timer){timer->stop();timer->forget();timer=nullptr;}
    text.reset();
    if(frame){for(auto* menu:menus)if(menu)menu->unregisterOptionMenuListener(this);for(auto* menu:modMenus)if(menu)menu->unregisterOptionMenuListener(this);frame->close();frame=nullptr;surface=nullptr;menus.fill(nullptr);modMenus.fill(nullptr);menuOpen.fill(false);modMenuOpen.fill(false);}
    return CPluginView::removed();
}
double EditorVstGui::editorValue(int i)const{return owner.control(i);}
void EditorVstGui::editorBegin(int i){owner.gestureBegin(i);}
void EditorVstGui::editorSet(int i,double v){owner.gestureValue(i,v);}
void EditorVstGui::editorEnd(int i){owner.gestureEnd(i);}
double EditorVstGui::editorModValue(int i)const{return owner.modControl(i);}
void EditorVstGui::editorModBegin(int i){owner.modGestureBegin(i);}
void EditorVstGui::editorModSet(int i,double v){owner.modGestureValue(i,v);}
void EditorVstGui::editorModEnd(int i){owner.modGestureEnd(i);}
double EditorVstGui::editorInitLevel()const{return owner.initLevel();}
bool EditorVstGui::editorOldAttackSv02()const{return owner.getParamNormalized(oldAttackSv02ID)>=.5;}
bool EditorVstGui::editorLyricsLocked()const{return owner.lyricsLocked();}
void EditorVstGui::editorAction(int action){
    if (action==VoiceDataSetup) {
        Steinberg::openURLInDefaultApplication("https://github.com/alexknip-producer/Stimmverk/blob/feature/external-voice-data/roms/README.md");
        return;
    }
    if (action==LoadVoiceData || action==LocateVoiceData) {
        using Selector=VSTGUI::CNewFileSelector;
        const int model=owner.currentModel();
        const bool folder=action==LocateVoiceData;
        auto* selector=Selector::create(frame,folder ? Selector::kSelectDirectory : Selector::kSelectFile);
        if (!selector) { surface->voiceDataError(model,"File selector unavailable"); return; }
        selector->setTitle(folder ? "Locate ROM folder" : model==JV_VTRX_SV01 ? "Load SC-01 ROM" : "Load SSI-263A ROM");
        if (selector->runModal() && selector->getNumSelectedFiles()) {
            auto* error=jv_import_voice_data(model,selector->getSelectedFile(0),folder);
            surface->voiceDataError(model,error);
            if (!error) owner.refreshVoiceScores();
        }
        selector->forget();
        return;
    }
    if(action==ToggleModPage){modPage=!modPage;surface->setModPage(modPage);text->setVisible(!modPage);for(auto* menu:menus)if(menu)menu->setVisible(!modPage);for(auto* menu:modMenus)menu->setVisible(modPage);}
    else if(action==ToggleOldAttackSv02)owner.toggleOldAttackSv02();
    else if(action==ToggleLyricsLock){owner.setLyricsLocked(!owner.lyricsLocked());surface->invalid();}
    else if(action==PreviousLine)owner.pick((owner.currentLine()+lineCount-1)%lineCount);
    else if(action==NextLine)owner.pick((owner.currentLine()+1)%lineCount);
    else if(action==ResetLine)owner.pick(owner.currentLine());
    else if(action==ClearText || action==RestoreText){
        std::string value,committed;
        if(action==ClearText && owner.getRecentlyClearedText(value,committed))action=RestoreText;
        else if(action==ClearText){auto current=text->value();if(current.empty())return;owner.rememberClearedText(std::move(current));}
        else if(!owner.getClearedText(value,committed))return;
        if(action==RestoreText && !owner.restoreClearedDocument(displayModel))return;
        text->setValue(value);
        invalidDraft=(action!=RestoreText || value!=committed) && !owner.setDocument(value,displayModel,-1,&draftErrors[displayModel]);
        surface->setTextError(invalidDraft,draftErrors[displayModel]);
        if(!invalidDraft){lastText=value;seenRevision=owner.version();}
        seenWord=~uint64_t{0};
    }
    else if(action==InitPreset || action==RestoreInit){owner.initPreset(action==RestoreInit);surface->invalid();}
}
void EditorVstGui::valueChanged(VSTGUI::CControl* control){
    int tag=control->getTag();
    if(tag>=10 && tag<29){int idx=tag-10,selected=modMenus[size_t(idx)]->getCurrentIndex();
        if(idx<16 && idx%2){int itemIndex=-1;auto* root=modMenus[size_t(idx)];auto* chosen=root->getLastItemMenu(itemIndex);
            auto* item=chosen ? chosen->getEntry(itemIndex):nullptr;if(!item)return;selected=item->getTag();}
        if(selected<0 || (idx<16 && idx%2 && selected>=modDestinationCount))return;
        int param=idx<16 ? (idx/2)*3+idx%2 : lfoBase(idx-16)+2;
        int steps=modSteps(param);owner.modGestureBegin(param);owner.modGestureValue(param,selected/double(steps));owner.modGestureEnd(param);return;}
    if(tag<0 || tag>=int(menus.size()) || !menus[size_t(tag)])return;
    int selected=menus[size_t(tag)]->getCurrentIndex();if(selected<0)return;
    if(tag==0 && selected>=0 && selected<int(std::size(menuLanguages)))owner.setLanguage(menuLanguages[selected]);
    else {int id=tag==2 ? PitchBendRange:tag==3 ? GlideDirection:Vtrx;owner.gestureBegin(id);owner.gestureValue(id,tag==4 ? jv_vtrx_normalized(selected):selected/(tag==2 ? 12.:2.));owner.gestureEnd(id);}
    // Only an explicit popup selection opens the guide. Host changes and wheel
    // gestures retain the normal model selection behaviour.
    if (tag==4 && menuOpen[4] && !jv_voice_available(selected)) editorAction(VoiceDataSetup);
}
void EditorVstGui::onOptionMenuPrePopup(VSTGUI::COptionMenu* menu){int tag=menu->getTag();if(tag>=0 && tag<int(menuOpen.size()))menuOpen[size_t(tag)]=true;else if(tag>=10 && tag<29)modMenuOpen[size_t(tag-10)]=true;}
void EditorVstGui::onOptionMenuPostPopup(VSTGUI::COptionMenu* menu){int tag=menu->getTag();if(tag>=0 && tag<int(menuOpen.size()))menuOpen[size_t(tag)]=false;else if(tag>=10 && tag<29)modMenuOpen[size_t(tag-10)]=false;}
void EditorVstGui::textChanged(int replacedRow){
    if(!text || displayModel<0)return;
    std::string current=text->value();
    if(current!=lastText) {
        conversionFailed=false;
        invalidDraft=!owner.setDocument(current,displayModel,replacedRow,&draftErrors[displayModel]);
        if(!invalidDraft){lastText=current;seenRevision=owner.version();}
    } else invalidDraft=false;
    surface->setTextError(invalidDraft || conversionFailed,draftErrors[displayModel]);
}
void EditorVstGui::refresh(){
    if(!frame||!text)return;
    textChanged();
    int modelNow=owner.currentModel();
    bool switched=modelNow!=displayModel;
    if(switched && displayModel>=0)drafts[displayModel]=invalidDraft ? text->value() : "";
    uint32_t version=owner.version();
    if(version!=seenRevision || switched){
        displayModel=modelNow;
        auto wanted=owner.displayedDocument(displayModel);
        if(switched){invalidDraft=!drafts[displayModel].empty();conversionFailed=false;}
        if(!invalidDraft || switched){
            lastText=wanted;
            const auto& shown=invalidDraft ? drafts[displayModel] : lastText;
            if(shown!=text->value())text->setValue(shown);
        }
        surface->setTextError(invalidDraft || conversionFailed,draftErrors[displayModel]);
        languageIndex=menuLanguageIndex(owner.currentLanguage());seenRevision=version;
        if(switched)seenWord=~uint64_t{0};
    }
    auto setMenu=[&](int i,int value){if(!menuOpen[size_t(i)] && !menus[size_t(i)]->isEditing() && menus[size_t(i)]->getCurrentIndex()!=value){menus[size_t(i)]->setCurrent(value,value>=0);menus[size_t(i)]->invalid();}};
    int currentLine=owner.currentLine();text->setActiveLine(currentLine);
    setMenu(0,menuLanguageIndex(owner.currentLanguage()));setMenu(2,int(std::round(owner.control(PitchBendRange)*12)));setMenu(3,int(std::round(owner.control(GlideDirection)*2)));
    const int model=jv_vtrx_index(owner.control(Vtrx));
    auto* models=menus[4];
    if (!menuOpen[4]) {
        for (int chip : {JV_VTRX_SV01,JV_VTRX_SV02}) {
            const char* missing=chip==JV_VTRX_SV01 ? "SV01 ROM missing" : "SV02 ROM missing";
            const char* title=jv_voice_available(chip) ? vtrxProfileNames[chip] : missing;
            auto* item=models->getEntry(chip);
            if (item->getTitle()!=title) {
                item->setTitle(title);
                models->invalid();
            }
        }
    }
    setMenu(4,model);
    if(modPage)for(int i=0;i<19;++i){int param=i<16 ? (i/2)*3+i%2 : lfoBase(i-16)+2;int value=int(std::round(owner.modControl(param)*modSteps(param)));auto* m=modMenus[size_t(i)];
        if(!modMenuOpen[size_t(i)] && !m->isEditing()){
            if(i<16 && i%2){auto* destination=static_cast<EditorMenu*>(m);if(destination->destination!=value){destination->destination=value;destination->invalid();}}
            else if(m->getCurrentIndex()!=value){m->setCurrent(value);m->invalid();}}}
    if(text->hasFocus() && !text->independentWordHighlight())seenWord=~uint64_t{0};else {
        uint64_t word=owner.currentWord();if(uint32_t(word>>32)!=owner.version())word=0;
        if(word!=seenWord){if(word)text->selectWord(int((word>>20)&15)-1,wordFirst(word),wordLast(word));
            else if(seenWord && seenWord!=~uint64_t{0})text->clearSelection();seenWord=word;}}
    const bool ready=jv_voice_available(model);
    bool changed=ready!=voiceReady;
    voiceReady=ready;
    for(int i=0;i<controlCount;++i){double v=owner.control(i);if(last[i]!=v){last[i]=v;changed=true;}}
    bool oldAttack=editorOldAttackSv02();if(oldAttack!=oldAttackWasEnabled){oldAttackWasEnabled=oldAttack;changed=true;}
    bool locked=owner.lyricsLocked();if(locked!=lockWasEnabled){lockWasEnabled=locked;changed=true;}
    for(int i=0;i<modParamCount;++i){double v=owner.modControl(i);if(lastMod[i]!=v){lastMod[i]=v;changed=true;}}
    bool initLit=owner.initLevel()>0;
    if((changed || initLit || initWasLit) && surface)surface->invalid();
    initWasLit=initLit;
}
