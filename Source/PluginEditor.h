#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include <array>
#include <cstdint>
#include <map>
#include <vector>

enum class CyberViewMode : int
{
    Rack   = 0,
    Studio = 1,
    Stage  = 2
};

//==============================================================================
// Cache compartido en RAM (1 copia para todas las instancias abiertas):
// Lazy Loading de las 2 dimensiones y 7 fuentes (~70% menos RAM UI!),
// Perillas 2x, Caratulas VU Neon 2x, 3 Fondos de Chasis 2x y Stage 2x.
//==============================================================================
struct Shared2077Assets
{
    Shared2077Assets();

    const juce::Image& getOrCreateKnobCapCache (int diameterPx);
    const juce::Image& getOrCreateVuFaceplate (int width, int height, bool showGR);
    const juce::Image& getOrCreateEditorBg (int width, int height, CyberViewMode viewMode);
    const juce::Image& getOrCreateStageRoomBg (int roomIdx, int width, int height);
    const juce::Image& getSourceImage (int idx);

    // 5 atriles clasicos reciclados para SURFACE (Neon Alley) con tinte frio nocturno
    std::array<juce::Image, 3> alleyMicImgs;
    std::array<juce::Image, 2> alleyFarImgs;

    // 4 microfonos industriales colgantes para HYPER (Underworld Subway)
    std::array<juce::Image, 4> subMicImgs;

private:
    juce::Image loadRoomRawTemp (int roomIdx) const;
    static juce::Image loadBinaryResourceImage (int resIdx);

    std::array<int, 2> roomResIdx   { -1, -1 }; // 0: Neon Alley, 1: Underworld Subway
    std::array<int, 14> sourceResIdx { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    std::array<juce::Image, 14> sourceImgs;

    std::map<int, juce::Image> knobCapCache;

    juce::Image vuFaceOut, vuFaceGr;
    int vuOutW = 0, vuOutH = 0;
    int vuGrW  = 0, vuGrH  = 0;

    juce::Image bgNormal, bgExpanded, bgRack;
    int bgNormW = 0, bgNormH = 0;
    int bgExpW  = 0, bgExpH  = 0;
    int bgRackW = 0, bgRackH = 0;

    std::array<juce::Image, 4> stageRoomCache;
    std::array<int, 4> stageRoomW { 0, 0, 0, 0 }, stageRoomH { 0, 0, 0, 0 };
};

//==============================================================================
// Cyber2077LookAndFeel (Anodizado oscuro + Cian #2cf5ff + Magenta #ff3bd4)
//==============================================================================
class Cyber2077LookAndFeel : public juce::LookAndFeel_V4
{
public:
    Cyber2077LookAndFeel();

    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                           juce::Slider& slider) override;

    void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle style, juce::Slider& slider) override;

    void drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox& box) override;

    void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                               const juce::Colour& backgroundColour,
                               bool isHighlighted, bool isDown) override;

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                           bool isHighlighted, bool isDown) override;

private:
    juce::SharedResourcePointer<Shared2077Assets> assets;
};

class UserComboBox : public juce::ComboBox
{
public:
    std::function<void()> onUserPopupOpened;

    void showPopup() override
    {
        if (onUserPopupOpened) onUserPopupOpened();
        juce::ComboBox::showPopup();
    }
};

//==============================================================================
// CyberMiniIconButton (Flechas vectoriales nitidas < y > en estetica 2077)
//==============================================================================
class CyberMiniIconButton : public juce::Button
{
public:
    enum class IconType { Prev, Next };

    CyberMiniIconButton (const juce::String& name, IconType type)
        : juce::Button (name), iconType (type)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void paintButton (juce::Graphics& g, bool isOver, bool isDown) override;

private:
    IconType iconType;
};

//==============================================================================
// CyberSlotTabButton (Selector MAIN | 2:HARM | 3:FAR L | 4:FAR R con LED activo)
//==============================================================================
class CyberSlotTabButton : public juce::Button
{
public:
    explicit CyberSlotTabButton (const juce::String& name) : juce::Button (name)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void setSelected (bool sel)      { if (selected != sel)     { selected = sel;     repaint(); } }
    void setModuleActive (bool act)  { if (moduleActive != act) { moduleActive = act; repaint(); } }

    void paintButton (juce::Graphics& g, bool isOver, bool isDown) override;

private:
    bool selected = false;
    bool moduleActive = false;
};

//==============================================================================
// CyberVuMeter (Caratula 2x pre-renderizada + pausa GPU cuando esta oculto)
//==============================================================================
class CyberVuMeter : public juce::Component, private juce::Timer
{
public:
    explicit CyberVuMeter (ShangriLab2077Processor& proc);
    void setShowGainReduction (bool gr) { showGR = gr; lastPaintedNeedle = -1.0f; repaint(); }
    bool isShowingGainReduction() const { return showGR; }

    void paint (juce::Graphics& g) override;

private:
    void timerCallback() override;
    ShangriLab2077Processor& processor;
    juce::SharedResourcePointer<Shared2077Assets> assets;
    float smoothedNeedle = 0.0f;
    float lastPaintedNeedle = -1.0f;
    bool showGR = false;
};

//==============================================================================
// Cyber4MicStagePad v2.0 (Cache 2x reutilizable + Arrastre directo 60 Hz +
// Shift axis-lock + Anti-colision de etiquetas + Lazy Sources)
//==============================================================================
class Cyber4MicStagePad : public juce::Component, private juce::Timer
{
public:
    explicit Cyber4MicStagePad (ShangriLab2077Processor& proc);
    ~Cyber4MicStagePad() override;

    void setSnapToCenter (bool snap) { snapToCenter = snap; }
    void setLinkFar (bool link)      { linkFar = link; stageStaticDirty = true; repaint(); }
    bool isFarLinked() const         { return linkFar; }
    void setShowTipsOverlay (bool show) { showTipsOverlay = show; repaint(); }
    void invalidateStage()           { stageStaticDirty = true; repaint(); }
    void setSelectedStand (int idx);
    int getSelectedStand() const     { return selectedStand; }
    void centerStand (int idx);

    std::function<void (int)> onSelectedStandChanged;

    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

private:
    struct VisualSnapshot
    {
        bool roomOn = true, freezeOn = false, phaseSafe = true, mainStereo = false;
        bool mic2Flipped = false, farFlipped = false;
        int modeIdx = 1, roomIdx = 0, sourceIdx = 0, harmMode = 0;
        std::uint8_t soloMask = 0;
        float pairSpread = 1.0f;
        std::array<float, 4> x {}, y {}, g {};

        bool differsFrom (const VisualSnapshot& o) const noexcept
        {
            if (roomOn != o.roomOn || freezeOn != o.freezeOn || phaseSafe != o.phaseSafe
                || mainStereo != o.mainStereo || mic2Flipped != o.mic2Flipped || farFlipped != o.farFlipped
                || modeIdx != o.modeIdx || roomIdx != o.roomIdx || sourceIdx != o.sourceIdx
                || harmMode != o.harmMode || soloMask != o.soloMask
                || std::abs (pairSpread - o.pairSpread) > 0.001f)
                return true;

            for (size_t i = 0; i < 4; ++i)
            {
                if (std::abs (x[i] - o.x[i]) > 0.0005f
                    || std::abs (y[i] - o.y[i]) > 0.0005f
                    || std::abs (g[i] - o.g[i]) > 0.001f)
                    return true;
            }
            return false;
        }
    };

    inline float loadP (const std::atomic<float>* ptr) const noexcept
    {
        return ptr != nullptr ? ptr->load (std::memory_order_relaxed) : 0.0f;
    }

    bool isStandFlipped (int idx) const noexcept;
    bool isStandOnCeiling (int idx) const noexcept;
    void timerCallback() override;
    VisualSnapshot captureSnapshot() const;
    void beginDragGesture (int standIdx);
    void endDragGesture();
    juce::Point<float> getStandAnchorPos (int idx, juce::Rectangle<float> area) const;
    float getStandScale (int idx) const;
    float getStandVisualHeight (int idx, float scale) const;
    juce::Rectangle<float> getStandTagRect (int idx, juce::Rectangle<float> area) const;
    int findTargetStand (juce::Point<float> pt, juce::Rectangle<float> area, float& outMinDist, bool preferSelected) const;
    void updateStandFromAnchorPoint (int idx, juce::Point<float> targetAnchor, juce::Rectangle<float> area);
    void drawHangingMicFallback (juce::Graphics& g, juce::Point<float> anchor, float vh, int idx, juce::Colour col, float alpha) const;
    void drawTipsOverlay (juce::Graphics& g, juce::Rectangle<float> area, int roomIdx) const;
    void renderStageScene (juce::Graphics& g, int cw, int ch);
    void rebuildStageStaticCache (int w, int h);

    ShangriLab2077Processor& processor;
    juce::AudioProcessorValueTreeState& apvts;
    juce::SharedResourcePointer<Shared2077Assets> assets;

    std::atomic<float>* pRoomOn = nullptr;
    std::atomic<float>* pFreezeOn = nullptr;
    std::atomic<float>* pPhaseAlign = nullptr;
    std::atomic<float>* pMainStereo = nullptr;
    std::atomic<float>* pMode = nullptr;
    std::atomic<float>* pRoom = nullptr;
    std::atomic<float>* pSource = nullptr;
    std::atomic<float>* pMic2HarmMode = nullptr;
    std::atomic<float>* pMic2Flipped = nullptr;
    std::atomic<float>* pFarFlipped = nullptr;
    std::atomic<float>* pPairSpread = nullptr;
    std::array<std::atomic<float>*, 4> pMicX {}, pMicY {}, pMicGain {};

    VisualSnapshot lastSnapshot;
    bool snapshotInitialized = false;
    bool snapToCenter = true;
    bool linkFar = true;
    bool showTipsOverlay = false;
    bool isDragging = false;
    bool dragGestureActive = false;
    int dragGestureStand = -1;
    bool dragGestureLinked = false;
    int selectedStand = 0;
    int hoveredStand = -1;
    juce::Point<float> dragOffset { 0.0f, 0.0f };
    juce::Point<float> dragStartAnchor { 0.0f, 0.0f };
    int dragAxisLock = 0;

    juce::Image stageStaticCache;
    int stageStaticW = 0, stageStaticH = 0;
    bool stageStaticDirty = true;
};

//==============================================================================
// ScaledCanvasRoot (Contenedor logico escalable suavemente 75%..135%)
//==============================================================================
class ScaledCanvasRoot : public juce::Component
{
public:
    ScaledCanvasRoot() { setOpaque (true); }
    std::function<void (juce::Graphics&)> onPaint;
    void paint (juce::Graphics& g) override { if (onPaint) onPaint (g); }
};

class ShangriLab2077Editor : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit ShangriLab2077Editor (ShangriLab2077Processor&);
    ~ShangriLab2077Editor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void layoutControls();
    void openIRFileChooser();
    void applyFactoryPreset (int idx);
    void rebuildPresetMenu (const juce::String& selectPathOrEmpty = {}, int selectFactoryIdx = -1);
    void syncPresetBoxSelectionOnly (const juce::String& selectPathOrEmpty, int selectFactoryIdx);
    void selectPresetByMenuId (int menuId);
    void stepPreset (int delta);
    void showPresetPackMenu();
    void openSavePresetDialog();
    void openImportPackDialog();
    void syncUiPrefsFromState();
    void updateAbButtonsUI();
    void updateSoloButtonsUI();
    void updateSelectedStandButtonsUI (int selIdx);
    void updateHqModeButtonText();
    void updateModeVisuals (int modeIdx);
    void updateFlipButtonsUI();
    void updateDelayTimeFormatting();
    void setActiveEqSlot (int slotIdx);
    void updateEqSlotButtonsUI();
    void mirrorEqParamIfLinked (const juce::String& suffix, float plainVal);
    void setViewMode (CyberViewMode nextMode);
    void updateViewModeButtonsUI();
    void updateRackStageStatusUI();
    void endLinkedFarGesture();

    void setupKnob (juce::Slider& slider, juce::Label& label, const juce::String& text, int dragSensitivityPx = 360);
    void setupEqFader (juce::Slider& slider, juce::Label& label, const juce::String& text);
    void setupStandKnob (juce::Slider& slider, juce::TextButton& selectBtn, const juce::String& text, int standIdx);
    void setupCombo (juce::ComboBox& box, const juce::StringArray& items, juce::Label& label, const juce::String& text);

    ShangriLab2077Processor& audioProcessor;
    juce::SharedResourcePointer<Shared2077Assets> assets;
    Cyber2077LookAndFeel cyberLAF;
    ScaledCanvasRoot canvasRoot;
    CyberVuMeter vuMeter;
    Cyber4MicStagePad roomPad;
    juce::TooltipWindow tooltipWindow { this, 550 };

    std::atomic<float>* pMode = nullptr;
    std::atomic<float>* pSource = nullptr;
    std::atomic<float>* pRoom = nullptr;
    std::atomic<float>* pRoomOn = nullptr;
    std::atomic<float>* pMic2Flipped = nullptr;
    std::atomic<float>* pFarFlipped = nullptr;
    std::atomic<float>* pDelaySync = nullptr;
    std::atomic<float>* pChamberType = nullptr;
    std::atomic<float>* pEqOn = nullptr;
    std::array<std::atomic<float>*, 3> pMicEqOn {};

    std::unique_ptr<juce::FileChooser> fileChooser;
    CyberViewMode viewMode = CyberViewMode::Studio;
    float lastSavedUiScale = 1.0f;
    float pendingUiScale = 1.0f;
    bool  uiScaleDirty = false;
    bool  isSwitchingViewMode = false;
    int   viewSwitchGraceTicks = 0;
    bool  lastRoomOnUi = true;
    int   lastRoomIdxUi = -1;

    bool syncingFarGains = false;
    bool isApplyingPreset = false;
    bool sourcePopupWasActive = false;
    int sourceGraceTicks = 0;
    int linkedFarPartnerIdx = -1;
    int activeEqSlot = 0; // 0: MAIN, 1: 2:HARM, 2: 3:FAR L, 3: 4:FAR R
    bool isSwitchingEqSlot = false;
    bool syncingLinkedEq = false;
    std::array<bool, 4> lastEqOnUi { true, false, false, false };
    int lastModeIdx = -1;
    bool lastHqBtnState = true;
    bool lastMic2Flip = false;
    bool lastFarFlip = false;
    bool lastDelaySync = true;
    int lastChamberType = -1;
    int lastAbSlotUi = -1;
    std::uint32_t lastStateRevision = 0;
    juce::String lastIrName;

    struct PresetEntry
    {
        int menuId = 1;
        bool isFactory = true;
        int factoryIdx = 0;
        juce::String bankName;
        juce::String displayName;
        juce::File file;
    };
    std::vector<PresetEntry> presetEntries;
    int activePresetMenuId = 1;

    // Header & Utility Bar
    juce::Label presetLbl;
    CyberMiniIconButton prevPresetBtn { "PrevPreset", CyberMiniIconButton::IconType::Prev };
    juce::ComboBox presetBox;
    CyberMiniIconButton nextPresetBtn { "NextPreset", CyberMiniIconButton::IconType::Next };
    juce::TextButton presetMenuBtn { "PACK" };
    juce::TextButton abABtn    { "A" };
    juce::TextButton abBBtn    { "B" };
    juce::TextButton abCopyBtn { "A>B" };
    juce::ToggleButton snapCenterBtn { "SNAP CENTER" };
    juce::ToggleButton link34Btn     { "LINK 3+4" };
    juce::TextButton centerSelBtn    { "CENTER MIC" };
    juce::ToggleButton rackStageBtn  { "STAGE ON: ALLEY" };
    juce::ToggleButton hqModeBtn     { "MIXING 2x HQ" };
    juce::TextButton tipsBtn         { "i TIPS" };
    juce::TextButton viewRackBtn     { "RACK" };
    juce::TextButton viewStudioBtn   { "STUDIO" };
    juce::TextButton viewStageBtn    { "STAGE" };

    // Master Utility Buttons
    juce::ToggleButton monoCheckBtn { "MONO" };
    juce::ToggleButton ioLockBtn    { "IN/OUT LOCK" };

    // Stage Buttons
    juce::TextButton solo1Btn { "S" }, solo2Btn { "S" }, solo3Btn { "S" }, solo4Btn { "S" };
    juce::TextButton mic2FlipBtn { "F" }, farFlipBtn { "F" };
    juce::TextButton mic1SelBtn, mic2SelBtn, mic3SelBtn, mic4SelBtn;

    juce::ToggleButton phaseAlignBtn { "PHASE SAFE" };
    juce::ToggleButton phaseInvBtn   { "POLARITY INV" };
    juce::ToggleButton cyberFxOnBtn  { "CYBER FX ON" };
    juce::ToggleButton freezeBtn     { "FREEZE" };
    juce::ToggleButton roomDeMudBtn  { "DE-MUD" };
    juce::ToggleButton mainStereoBtn { "CORE XY" };
    juce::ToggleButton roomOnBtn     { "STAGE ON" };
    juce::ToggleButton delaySyncBtn  { "SYNC" };
    juce::ToggleButton chamberOnBtn  { "ON" };
    CyberSlotTabButton eqSlotMainBtn { "MAIN" };
    CyberSlotTabButton eqSlotMic2Btn { "2:HARM" };
    CyberSlotTabButton eqSlotMic3Btn { "3:FAR L" };
    CyberSlotTabButton eqSlotMic4Btn { "4:FAR R" };
    juce::Label        eqSlotInfoLbl;
    juce::ToggleButton eqOnBtn       { "EQ ON" };
    juce::ToggleButton compOnBtn     { "DYN ON" };
    juce::ToggleButton compScLinkBtn { "SC LINK" };
    juce::ToggleButton compScFiltBtn { "SC FILTER" };
    juce::ToggleButton parCompOnBtn  { "PAR CRUSH" };
    juce::TextButton vuModeBtn       { "VU: OUT" };
    juce::TextButton loadIRBtn       { "LOAD IR (.WAV)" };
    juce::Label irNameLbl;

    UserComboBox sourceBox;
    juce::ComboBox modeBox, chainBox, fxRouteBox, roomBox, harmModeBox, driveModeBox, chamberBox;
    juce::ComboBox eqModeBox, compBox, parRouteBox;
    juce::Label modeLbl, chainLbl, fxRouteLbl, sourceLbl, roomLbl, harmModeLbl, driveModeLbl, chamberLbl;
    juce::Label eqModeLbl, compLbl, parRouteLbl;

    juce::Slider bitcrushSlider, warbleSlider, inGainSlider, driveSlider;
    juce::Slider mic1GainSlider, mic2GainSlider, mic3GainSlider, mic4GainSlider;
    juce::Slider pairWidthSlider, roomAtkSlider, airTailSlider;
    juce::Slider chMixSlider, chDecaySlider, chPreSlider, chWidthSlider;
    juce::Slider eqHpfSlider, eqLpfSlider;
    std::array<juce::Slider, 6> eqBandSliders;
    std::array<juce::Label,  6> eqBandLbls;
    juce::Slider compThreshSlider, compMixSlider, parAmtSlider, outGainSlider;

    juce::Label bitcrushLbl, warbleLbl, inGainLbl, driveLbl;
    juce::Label pairWidthLbl, roomAtkLbl, airTailLbl;
    juce::Label chMixLbl, chDecayLbl, chPreLbl, chWidthLbl;
    juce::Label eqHpfLbl, eqLpfLbl;
    juce::Label compThreshLbl, compMixLbl, parAmtLbl, outGainLbl;

    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAtt  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;

    std::unique_ptr<ButtonAtt> phaseAlignAtt, phaseInvAtt, hqModeAtt, cyberFxOnAtt;
    std::unique_ptr<ButtonAtt> freezeAtt, roomDeMudAtt, mainStereoAtt, roomOnAtt;
    std::unique_ptr<ButtonAtt> mic2FlipAtt, farFlipAtt, delaySyncAtt, chamberOnAtt;
    std::unique_ptr<ButtonAtt> eqOnAtt, compOnAtt, compScLinkAtt, compScFiltAtt, parCompOnAtt;

    std::unique_ptr<ComboAtt>  modeAtt, chainAtt, fxRouteAtt, sourceAtt, roomAtt, harmModeAtt, driveModeAtt, chamberAtt;
    std::unique_ptr<ComboAtt>  eqModeAtt, compAtt, parRouteAtt;

    std::unique_ptr<SliderAtt> bitcrushAtt, warbleAtt, inGainAtt, driveAtt;
    std::unique_ptr<SliderAtt> mic1GainAtt, mic2GainAtt, mic3GainAtt, mic4GainAtt;
    std::unique_ptr<SliderAtt> pairWidthAtt, roomAtkAtt, airTailAtt;
    std::unique_ptr<SliderAtt> chMixAtt, chDecayAtt, chPreAtt, chWidthAtt;
    std::unique_ptr<SliderAtt> eqHpfAtt, eqLpfAtt;
    std::array<std::unique_ptr<SliderAtt>, 6> eqBandAtts;
    std::unique_ptr<SliderAtt> compThreshAtt, compMixAtt, parAmtAtt, outGainAtt;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShangriLab2077Editor)
};
