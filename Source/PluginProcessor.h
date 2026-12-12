#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "DSP/CyberModules.h"
#include "DSP/CyberAcousticEngine.h"
#include <array>
#include <cstdint>

class ShangriLab2077Processor : public juce::AudioProcessor,
                                private juce::AsyncUpdater
{
public:
    ShangriLab2077Processor();
    ~ShangriLab2077Processor() override { cancelPendingUpdate(); }

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    void loadCustomIR (const juce::File& file);
    juce::String getLoadedIRName() const { return acousticEngine.getLoadedIRName(); }

    float getOutputVuDb() const { return outputVuDb.load (std::memory_order_relaxed); }
    float getCompGrDb() const   { return consoleChain.getMainCompGrDb(); }

    // Mascara de 4 bits para Solo Multiple (bit 0 = mic 1 .. bit 3 = mic 4; 0 = sin solo)
    void setSoloMask (std::uint8_t mask) { soloMask.store (mask & 0x0Fu, std::memory_order_relaxed); }
    std::uint8_t getSoloMask() const     { return soloMask.load (std::memory_order_relaxed); }
    std::uint32_t getStateRevision() const noexcept { return stateRevision.load (std::memory_order_relaxed); }

    // Monitoreo MONO rapido en Master
    void setMonoCheck (bool mono) noexcept { monoCheckAtomic.store (mono, std::memory_order_relaxed); }
    bool isMonoCheck() const noexcept      { return monoCheckAtomic.load (std::memory_order_relaxed); }

    // Comparador A / B en memoria (0% CPU)
    int  getActiveAbSlot() const noexcept { return activeAbSlot; }
    void selectAbSlot (int slotIdx);
    void copyActiveAbToOther();

    // Gestor de Presets y Packs (.shpreset en ~/Library/Audio/Presets/Ben Bocaz Audio/Shangri-Lab 2077)
    static juce::File getPresetsRootFolder();
    bool savePresetToFile (const juce::File& file);
    bool loadPresetFromFile (const juce::File& file, bool keepIoGains);

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    inline float loadParam (const std::atomic<float>* ptr) const noexcept
    {
        return ptr != nullptr ? ptr->load (std::memory_order_relaxed) : 0.0f;
    }

    double queryHostBpm() const noexcept;
    void updateFiltersAndChain (bool force = false);
    void processSourceVoicingStage (juce::AudioBuffer<float>& buffer, bool roomOn);
    void processRoomStage (juce::AudioBuffer<float>& buffer, int modeIdx, bool roomOn, double hostBpm, juce::AudioBuffer<float>* mainTapOut = nullptr);
    void processConsoleStage (juce::AudioBuffer<float>& buffer, bool hqMode);
    void processCyberFxStage (juce::AudioBuffer<float>& buffer, bool sideOnly);
    void processGlitchStage (const juce::AudioBuffer<float>& feedBuffer,
                             juce::AudioBuffer<float>& outputBuffer,
                             double hostBpm,
                             float extraPreDelayMs);

    double currentSampleRate = 44100.0;

    CyberSourceVoicing  sourceVoicing;
    CyberFxStage        cyberFxMain;
    CyberFxStage        cyberFxChamber;
    CyberConsoleChain   consoleChain;
    CyberAcousticEngine acousticEngine;

    juce::AudioBuffer<float> chamberScratch;
    juce::AudioBuffer<float> dryTapBuffer;
    juce::AudioBuffer<float> sideFxScratch;

    juce::SmoothedValue<float> smoothedInGain  { 1.0f };
    juce::SmoothedValue<float> smoothedOutGain { 1.0f };

    std::atomic<float> outputVuDb { -60.0f };
    std::atomic<std::uint8_t> soloMask { 0 };
    std::atomic<bool> monoCheckAtomic { false };
    std::atomic<std::uint32_t> stateRevision { 0 };
    std::atomic<bool> needsFilterRefresh { false };

    std::array<juce::ValueTree, 2> abSlots;
    int  activeAbSlot = 0;
    bool abInitialized = false;

    // Smart Auto-Sleep en silencios (0.0% CPU; jamas duerme mientras FREEZE esta activo!)
    int  silentSamplesCount = 0;
    bool isSleeping = false;

    // Punteros cacheados de APVTS (cero busquedas de strings en el hilo de audio)
    std::atomic<float>* pMode = nullptr;
    std::atomic<float>* pChainOrder = nullptr;
    std::atomic<float>* pPhaseAlign = nullptr;
    std::atomic<float>* pPhaseInvert = nullptr;
    std::atomic<float>* pHqMode = nullptr;

    std::atomic<float>* pCyberFxOn = nullptr;
    std::atomic<float>* pCyberFxRoute = nullptr;
    std::atomic<float>* pBitcrushAmt = nullptr;
    std::atomic<float>* pWarbleAmt = nullptr;

    std::atomic<float>* pSource = nullptr;
    std::atomic<float>* pRoom = nullptr;
    std::atomic<float>* pMic2HarmMode = nullptr;
    std::atomic<float>* pDriveMode = nullptr;
    std::atomic<float>* pDriveAmount = nullptr;
    std::atomic<float>* pInputGain = nullptr;

    std::atomic<float>* pRoomOn = nullptr;
    std::atomic<float>* pFreezeOn = nullptr;
    std::atomic<float>* pRoomDeMud = nullptr;
    std::atomic<float>* pMainStereo = nullptr;
    std::atomic<float>* pMic2Flipped = nullptr;
    std::atomic<float>* pFarFlipped = nullptr;
    std::atomic<float>* pPairSpread = nullptr;
    std::atomic<float>* pRoomAttack = nullptr;
    std::atomic<float>* pRoomAirTail = nullptr;

    std::array<std::atomic<float>*, 4> pMicX {};
    std::array<std::atomic<float>*, 4> pMicY {};
    std::array<std::atomic<float>*, 4> pMicGain {};

    std::atomic<float>* pChamberOn = nullptr;
    std::atomic<float>* pDelaySync = nullptr;
    std::atomic<float>* pChamberType = nullptr;
    std::atomic<float>* pChamberMix = nullptr;
    std::atomic<float>* pChamberDecay = nullptr;
    std::atomic<float>* pChamberPreDelay = nullptr;
    std::atomic<float>* pChamberWidth = nullptr;

    std::atomic<float>* pEqOn = nullptr;
    std::atomic<float>* pEqMode = nullptr;
    std::atomic<float>* pEqHpf = nullptr;
    std::atomic<float>* pEqLpf = nullptr;
    std::array<std::atomic<float>*, 6> pEqBand {};

    // EQs independientes 6 bandas + HPF/LPF + Flavor para 2:HARM, 3:FAR L, 4:FAR R
    std::array<std::atomic<float>*, 3> pMicEqOn {};
    std::array<std::atomic<float>*, 3> pMicEqMode {};
    std::array<std::atomic<float>*, 3> pMicEqHpf {};
    std::array<std::atomic<float>*, 3> pMicEqLpf {};
    std::array<std::array<std::atomic<float>*, 6>, 3> pMicEqBand {};

    std::atomic<float>* pCompOn = nullptr;
    std::atomic<float>* pCompType = nullptr;
    std::atomic<float>* pCompThresh = nullptr;
    std::atomic<float>* pCompMix = nullptr;
    std::atomic<float>* pCompScLink = nullptr;
    std::atomic<float>* pCompScFilter = nullptr;

    std::atomic<float>* pParCompOn = nullptr;
    std::atomic<float>* pParCompAmt = nullptr;
    std::atomic<float>* pParCompRoute = nullptr;

    std::atomic<float>* pOutputGain = nullptr;

    // Cache para evitar recalcular coeficientes cuando no se mueven controles
    int lastSrcIdx = -1;
    float lastOffAxis = -1.0f;
    int lastEqMode = -1;
    float lastHpf = -1.0f, lastLpf = -1.0f;
    std::array<float, 6> lastEqBands { -99.0f, -99.0f, -99.0f, -99.0f, -99.0f, -99.0f };
    std::array<bool,  3> lastMicEqOn { false, false, false };
    std::array<int,   3> lastMicEqMode { -1, -1, -1 };
    std::array<float, 3> lastMicEqHpf { -1.0f, -1.0f, -1.0f };
    std::array<float, 3> lastMicEqLpf { -1.0f, -1.0f, -1.0f };
    std::array<std::array<float, 6>, 3> lastMicEqBands {{
        { -99.0f, -99.0f, -99.0f, -99.0f, -99.0f, -99.0f },
        { -99.0f, -99.0f, -99.0f, -99.0f, -99.0f, -99.0f },
        { -99.0f, -99.0f, -99.0f, -99.0f, -99.0f, -99.0f }
    }};
    int lastCompType = -1;
    float lastThresh = -99.0f;
    bool lastScLink = false, lastScFilter = false;
    void handleAsyncUpdate() override { setLatencySamples (pendingLatencySamples.load (std::memory_order_relaxed)); }
    std::atomic<int> pendingLatencySamples { 0 };
    bool lastHqMode = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShangriLab2077Processor)
};
