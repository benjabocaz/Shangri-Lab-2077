#include "PluginProcessor.h"
#include "PluginEditor.h"

ShangriLab2077Processor::ShangriLab2077Processor()
    : AudioProcessor (BusesProperties()
        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Parameters", createParameterLayout())
{
    pMode            = apvts.getRawParameterValue ("mode");
    pChainOrder      = apvts.getRawParameterValue ("chainOrder");
    pPhaseAlign      = apvts.getRawParameterValue ("phaseAlign");
    pPhaseInvert     = apvts.getRawParameterValue ("phaseInvert");
    pHqMode          = apvts.getRawParameterValue ("hqMode");

    pCyberFxOn       = apvts.getRawParameterValue ("cyberFxOn");
    pCyberFxRoute    = apvts.getRawParameterValue ("cyberFxRoute");
    pBitcrushAmt     = apvts.getRawParameterValue ("bitcrushAmt");
    pWarbleAmt       = apvts.getRawParameterValue ("warbleAmt");

    pSource          = apvts.getRawParameterValue ("source");
    pRoom            = apvts.getRawParameterValue ("room");
    pMic2HarmMode    = apvts.getRawParameterValue ("mic2HarmMode");
    pDriveMode       = apvts.getRawParameterValue ("driveMode");
    pDriveAmount     = apvts.getRawParameterValue ("driveAmount");
    pInputGain       = apvts.getRawParameterValue ("inputGain");

    pRoomOn          = apvts.getRawParameterValue ("roomOn");
    pFreezeOn        = apvts.getRawParameterValue ("freezeOn");
    pRoomDeMud       = apvts.getRawParameterValue ("roomDeMud");
    pMainStereo      = apvts.getRawParameterValue ("mainStereo");
    pMic2Flipped     = apvts.getRawParameterValue ("mic2Flipped");
    pFarFlipped      = apvts.getRawParameterValue ("farFlipped");
    pPairSpread      = apvts.getRawParameterValue ("pairSpread");
    pRoomAttack      = apvts.getRawParameterValue ("roomAttack");
    pRoomAirTail     = apvts.getRawParameterValue ("roomAirTail");

    for (size_t i = 0; i < 4; ++i)
    {
        const juce::String pfx = "mic" + juce::String (static_cast<int> (i) + 1);
        pMicX[i]    = apvts.getRawParameterValue (pfx + "X");
        pMicY[i]    = apvts.getRawParameterValue (pfx + "Y");
        pMicGain[i] = apvts.getRawParameterValue (pfx + "Gain");
    }

    pChamberOn       = apvts.getRawParameterValue ("chamberOn");
    pDelaySync       = apvts.getRawParameterValue ("delaySync");
    pChamberType     = apvts.getRawParameterValue ("chamberType");
    pChamberMix      = apvts.getRawParameterValue ("chamberMix");
    pChamberDecay    = apvts.getRawParameterValue ("chamberDecay");
    pChamberPreDelay = apvts.getRawParameterValue ("chamberPreDelay");
    pChamberWidth    = apvts.getRawParameterValue ("chamberWidth");

    pEqOn            = apvts.getRawParameterValue ("eqOn");
    pEqMode          = apvts.getRawParameterValue ("eqMode");
    pEqHpf           = apvts.getRawParameterValue ("eqHpf");
    pEqLpf           = apvts.getRawParameterValue ("eqLpf");
    for (size_t b = 0; b < 6; ++b)
        pEqBand[b] = apvts.getRawParameterValue ("eqBand" + juce::String (static_cast<int> (b) + 1));

    for (size_t m = 0; m < 3; ++m)
    {
        const juce::String pfx = "eqMic" + juce::String (static_cast<int> (m) + 2);
        pMicEqOn[m]   = apvts.getRawParameterValue (pfx + "On");
        pMicEqMode[m] = apvts.getRawParameterValue (pfx + "Mode");
        pMicEqHpf[m]  = apvts.getRawParameterValue (pfx + "Hpf");
        pMicEqLpf[m]  = apvts.getRawParameterValue (pfx + "Lpf");
        for (size_t b = 0; b < 6; ++b)
            pMicEqBand[m][b] = apvts.getRawParameterValue (pfx + "Band" + juce::String (static_cast<int> (b) + 1));
    }

    pCompOn          = apvts.getRawParameterValue ("compOn");
    pCompType        = apvts.getRawParameterValue ("compType");
    pCompThresh      = apvts.getRawParameterValue ("compThresh");
    pCompMix         = apvts.getRawParameterValue ("compMix");
    pCompScLink      = apvts.getRawParameterValue ("compScLink");
    pCompScFilter    = apvts.getRawParameterValue ("compScFilter");

    pParCompOn       = apvts.getRawParameterValue ("parCompOn");
    pParCompAmt      = apvts.getRawParameterValue ("parCompAmt");
    pParCompRoute    = apvts.getRawParameterValue ("parCompRoute");

    pOutputGain      = apvts.getRawParameterValue ("outputGain");
}

juce::AudioProcessorValueTreeState::ParameterLayout ShangriLab2077Processor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;

    // Header / Routing Global
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "mode", "Mode", juce::StringArray { "Reverb (100% Wet)", "Cyber Stage" }, 1));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "chainOrder", "Routing", juce::StringArray {
            "EQ-Comp -> Stage / FX",
            "Comp-EQ -> Stage / FX",
            "Stage -> EQ-Comp -> FX",
            "Stage -> Comp-EQ -> FX",
            "Stage / FX -> Comp-EQ"
        }, 0));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("phaseAlign", "Phase Safe Auto-Align", true));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("phaseInvert", "Polarity Invert", false));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("hqMode", "Mixing 2x HQ (OFF = Tracking 0ms)", true));

    // Rack Izquierdo: CYBER FX (Default ON + Post-Stage con perillas en 0.00 -> 0% CPU en reposo, afecta CORE al mover!)
    p.push_back (std::make_unique<juce::AudioParameterBool> ("cyberFxOn", "Cyber FX Power", true));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "cyberFxRoute", "Cyber FX Routing", juce::StringArray { "Pre-Stage", "Post-Stage", "Wet Only" }, 1));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("bitcrushAmt", "Bitcrush / SRR", 0.0f, 1.0f, 0.00f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("warbleAmt",   "VHS Warble",     0.0f, 1.0f, 0.00f));

    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "source", "Stage Source", juce::StringArray {
            "Vocals", "Drums", "Synth / Keys", "Cyber Monitors",
            "Guitar Cab (Mono)", "Guitar Cab (Stereo)", "Bass / 808 Sub",
            "Line / Direct", "FRFR Cab (Mono)", "FRFR Cab (Stereo)",
            "Subway PA", "Arcade Cabinet", "Walkie-Talkie", "Cassette Boombox"
        }, 0));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "room", "Dimension", juce::StringArray { "SURFACE (Neon Alley)", "HYPER (Underworld)" }, 0));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "mic2HarmMode", "Stand 2 Mode", juce::StringArray { "DETUNE (Discord)", "CYBER CHORUS", "CYBER SLAP" }, 0));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "driveMode", "Cyber Drive Mode", juce::StringArray { "Neon Fold (Synth)", "Cyber Fuzz (Grit)", "VHS Chrome (Dark)" }, 2));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("driveAmount", "Cyber Drive", 0.0f, 1.0f, 0.00f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("inputGain",   "Input (dB)", -18.0f, 18.0f, 0.0f));

    // Centro: 3D CYBER STAGE + FREEZE + FLIP (Atril 2 -> -1 OCT | Atriles 3+4 -> REVERSE)
    p.push_back (std::make_unique<juce::AudioParameterBool> ("roomOn",      "Stage Power", true));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("freezeOn",    "Infinite Freeze", false));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("roomDeMud",   "Stage De-Mud", false));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("mainStereo",  "Core Stereo XY", false));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("mic2Flipped", "Stand 2 FLIP (-1 OCT)", false));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("farFlipped",  "Stands 3+4 FLIP (REVERSE)", false));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("pairSpread",  "Harm / Wide",  0.0f, 1.5f, 1.0f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("roomAttack",  "Stage Attack", 0.0f, 1.0f, 0.0f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("roomAirTail", "Air / Tail",   0.0f, 1.0f, 0.48f));

    // 4 Atriles: Default Blank Canvas (1:CORE 1.00 + 3/4:FAR sutiles 0.18, 2:HARM en 0.00)
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic1X",    "Core X",     -1.0f, 1.0f,  0.00f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic1Y",    "Core Y",      0.0f, 1.0f,  0.16f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic1Gain", "Core Level",  0.0f, 1.5f,  1.00f));

    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic2X",    "Stand 2 X",     -1.0f, 1.0f,  0.00f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic2Y",    "Stand 2 Y",      0.0f, 1.0f,  0.45f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic2Gain", "Stand 2 Level",  0.0f, 1.5f,  0.00f));

    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic3X",    "Far L X",     -1.0f, 1.0f, -0.58f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic3Y",    "Far L Y",      0.0f, 1.0f,  0.65f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic3Gain", "Far L Level",  0.0f, 1.5f,  0.18f));

    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic4X",    "Far R X",     -1.0f, 1.0f,  0.58f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic4Y",    "Far R Y",      0.0f, 1.0f,  0.65f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("mic4Gain", "Far R Level",  0.0f, 1.5f,  0.18f));

    // Rack Derecho: GLITCH & SHIMMER (OFF en Blank Canvas -> 0% CPU!)
    p.push_back (std::make_unique<juce::AudioParameterBool> ("chamberOn", "Glitch / Shimmer Power", false));
    p.push_back (std::make_unique<juce::AudioParameterBool> ("delaySync", "BPM Sync", true));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "chamberType", "Glitch / Shimmer Mode", juce::StringArray {
            "Reverse Sync Delay",
            "Cyber Phase-Flange",
            "Dark Shimmer Hall",
            "Metallic Slap / Tunnel",
            "Custom WAV IR"
        }, 1));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("chamberMix",      "Send Mix",       0.0f, 1.0f,   0.22f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("chamberDecay",    "Feedback/Decay", 0.10f, 1.0f,  0.58f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("chamberPreDelay", "Time / Note",    0.0f, 600.0f, 250.0f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("chamberWidth",    "Stereo Width",   0.0f, 1.5f,   1.15f));

    // Rack Abajo Izquierda: LO-FI GRAPHIC EQ (6 Bandas Neon + HPF / LPF Resonantes)
    p.push_back (std::make_unique<juce::AudioParameterBool> ("eqOn", "Lo-Fi EQ Power", true));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "eqMode", "Lo-Fi EQ Flavor", juce::StringArray {
            "Clean 2077 (Flat)", "Cassette (Warm)", "12-Bit DAC (Crunch)", "Broken Radio (Mid)"
        }, 0));
    p.push_back (std::make_unique<juce::AudioParameterFloat> (
        "eqHpf", "HPF (Hz)", juce::NormalisableRange<float> (20.0f, 1200.0f, 1.0f, 0.35f), 20.0f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> (
        "eqLpf", "LPF (Hz)", juce::NormalisableRange<float> (800.0f, 20000.0f, 1.0f, 0.35f), 20000.0f));

    static constexpr std::array<const char*, 6> bandNames {
        "EQ 60 Hz (dB)", "EQ 220 Hz (dB)", "EQ 750 Hz (dB)",
        "EQ 2 kHz (dB)", "EQ 5 kHz (dB)",  "EQ 12 kHz (dB)"
    };
    for (size_t b = 0; b < 6; ++b)
    {
        p.push_back (std::make_unique<juce::AudioParameterFloat> (
            "eqBand" + juce::String (static_cast<int> (b) + 1),
            bandNames[b], -12.0f, 12.0f, 0.0f));
    }

    // EQs independientes de 6 Bandas + HPF/LPF + Lo-Fi Flavor para Atriles 2, 3 y 4 (OFF por defecto -> 0% CPU!)
    const juce::StringArray eqFlavorNames {
        "Clean 2077 (Flat)", "Cassette (Warm)", "12-Bit DAC (Crunch)", "Broken Radio (Mid)"
    };
    static constexpr std::array<const char*, 3> standEqLbls { "2:HARM EQ ", "3:FAR L EQ ", "4:FAR R EQ " };
    for (int m = 2; m <= 4; ++m)
    {
        const juce::String pfx = "eqMic" + juce::String (m);
        const juce::String lbl (standEqLbls[static_cast<size_t> (m - 2)]);
        p.push_back (std::make_unique<juce::AudioParameterBool>   (pfx + "On",   lbl + "Power", false));
        p.push_back (std::make_unique<juce::AudioParameterChoice> (pfx + "Mode", lbl + "Flavor", eqFlavorNames, 0));
        p.push_back (std::make_unique<juce::AudioParameterFloat> (
            pfx + "Hpf", lbl + "HPF (Hz)", juce::NormalisableRange<float> (20.0f, 1200.0f, 1.0f, 0.35f), 20.0f));
        p.push_back (std::make_unique<juce::AudioParameterFloat> (
            pfx + "Lpf", lbl + "LPF (Hz)", juce::NormalisableRange<float> (800.0f, 20000.0f, 1.0f, 0.35f), 20000.0f));
        for (size_t b = 0; b < 6; ++b)
        {
            p.push_back (std::make_unique<juce::AudioParameterFloat> (
                pfx + "Band" + juce::String (static_cast<int> (b) + 1),
                lbl + bandNames[b], -12.0f, 12.0f, 0.0f));
        }
    }

    // Rack Abajo Centro: CYBER DYNAMICS & PARALLEL
    p.push_back (std::make_unique<juce::AudioParameterBool> ("compOn", "Dynamics Power", true));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "compType", "Dynamics Mode", juce::StringArray {
            "OTT Dark (3-Band)", "VCA Smash (Bus)", "Gate / Slicer (Chop)"
        }, 0));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("compThresh", "Threshold (dB)", -48.0f, 0.0f, 0.0f));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("compMix",    "Dynamics Mix",     0.0f, 1.0f,   0.50f));
    p.push_back (std::make_unique<juce::AudioParameterBool>  ("compScLink",   "SC Stereo Link", true));
    p.push_back (std::make_unique<juce::AudioParameterBool>  ("compScFilter", "SC HPF Filter",  false));

    p.push_back (std::make_unique<juce::AudioParameterBool>  ("parCompOn",  "Parallel Crush ON", false));
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("parCompAmt", "Parallel Blend", 0.0f, 1.0f, 0.35f));
    p.push_back (std::make_unique<juce::AudioParameterChoice> (
        "parCompRoute", "Parallel Route", juce::StringArray { "All Bus", "Stage Mics", "Glitch / Ch", "1:CORE Mic" }, 1));

    // Master Output
    p.push_back (std::make_unique<juce::AudioParameterFloat> ("outputGain", "Output (dB)", -18.0f, 12.0f, 0.0f));

    return { p.begin(), p.end() };
}

void ShangriLab2077Processor::loadCustomIR (const juce::File& file)
{
    if (! file.existsAsFile()) return;
    acousticEngine.loadCustomIR (file);
    apvts.state.setProperty ("customIRPath", file.getFullPathName(), nullptr);
}

double ShangriLab2077Processor::queryHostBpm() const noexcept
{
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm())
            {
                if (*bpm >= 30.0 && *bpm <= 280.0)
                    return *bpm;
            }
        }
    }
    return 120.0;
}

void ShangriLab2077Processor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;

    sourceVoicing.prepare  (sampleRate);
    cyberFxMain.prepare    (sampleRate);
    cyberFxChamber.prepare (sampleRate);
    consoleChain.prepare   (sampleRate, samplesPerBlock);
    acousticEngine.prepare (sampleRate, samplesPerBlock);

    // Pre-asignacion holgada para cero realocaciones en el hilo de audio
    const int safeSamples = std::max (4096, samplesPerBlock * 2);
    chamberScratch.setSize (2, safeSamples, false, false, true);
    dryTapBuffer.setSize   (2, safeSamples, false, false, true);
    sideFxScratch.setSize  (2, safeSamples, false, false, true);

    smoothedInGain.reset  (sampleRate, 0.020);
    smoothedInGain.setCurrentAndTargetValue  (CyberDspFast::fastDbToGain (loadParam (pInputGain)));
    smoothedOutGain.reset (sampleRate, 0.020);
    smoothedOutGain.setCurrentAndTargetValue (CyberDspFast::fastDbToGain (loadParam (pOutputGain)));

    const bool hqMode = loadParam (pHqMode) >= 0.5f;
    lastHqMode = hqMode;
    const int initLat = hqMode ? consoleChain.getOversampledLatencySamples() : 0;
    pendingLatencySamples.store (initLat, std::memory_order_relaxed);
    setLatencySamples (initLat);

    silentSamplesCount = 0;
    isSleeping = false;
    updateFiltersAndChain (true);
}

void ShangriLab2077Processor::releaseResources()
{
    acousticEngine.reset();
    consoleChain.reset();
    cyberFxMain.reset();
    cyberFxChamber.reset();
    sourceVoicing.reset();
    silentSamplesCount = 0;
    isSleeping = false;
}

bool ShangriLab2077Processor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    const auto inSet = layouts.getMainInputChannelSet();
    return inSet == juce::AudioChannelSet::stereo() || inSet == juce::AudioChannelSet::mono();
}

void ShangriLab2077Processor::updateFiltersAndChain (bool force)
{
    const int srcIdx = static_cast<int> (loadParam (pSource));
    const float mic1X = loadParam (pMicX[0]);
    const float mic1Y = loadParam (pMicY[0]);
    const float offAxisAngle = std::atan2 (std::abs (mic1X), 0.25f + mic1Y);
    const float offAxisNorm  = std::clamp (offAxisAngle / (juce::MathConstants<float>::pi * 0.42f), 0.0f, 1.0f);

    if (force || srcIdx != lastSrcIdx || std::abs (offAxisNorm - lastOffAxis) > 0.01f)
    {
        sourceVoicing.configure (srcIdx, offAxisNorm);
        lastSrcIdx  = srcIdx;
        lastOffAxis = offAxisNorm;
    }

    const int eqMode = static_cast<int> (loadParam (pEqMode));
    const float hpf  = loadParam (pEqHpf);
    const float lpf  = loadParam (pEqLpf);
    std::array<float, 6> bands {};
    bool eqChanged = force || (eqMode != lastEqMode)
                   || (std::abs (hpf - lastHpf) > 0.25f)
                   || (std::abs (lpf - lastLpf) > 1.0f);

    for (size_t b = 0; b < 6; ++b)
    {
        bands[b] = loadParam (pEqBand[b]);
        if (std::abs (bands[b] - lastEqBands[b]) > 0.01f)
            eqChanged = true;
    }

    if (eqChanged)
    {
        consoleChain.updateEq (eqMode, hpf, lpf, bands);
        lastEqMode  = eqMode;
        lastHpf     = hpf;
        lastLpf     = lpf;
        lastEqBands = bands;
    }

    for (size_t m = 0; m < 3; ++m)
    {
        const bool  mOn   = loadParam (pMicEqOn[m]) >= 0.5f;
        const int   mMode = static_cast<int> (loadParam (pMicEqMode[m]));
        const float mHpf  = loadParam (pMicEqHpf[m]);
        const float mLpf  = loadParam (pMicEqLpf[m]);
        std::array<float, 6> mBands {};
        bool mChg = force || (mOn != lastMicEqOn[m]) || (mMode != lastMicEqMode[m])
                 || (std::abs (mHpf - lastMicEqHpf[m]) > 0.25f)
                 || (std::abs (mLpf - lastMicEqLpf[m]) > 1.0f);
        for (size_t b = 0; b < 6; ++b)
        {
            mBands[b] = loadParam (pMicEqBand[m][b]);
            if (std::abs (mBands[b] - lastMicEqBands[m][b]) > 0.01f)
                mChg = true;
        }
        if (mChg)
        {
            acousticEngine.updateMicEq (static_cast<int> (m), mOn, mMode, mHpf, mLpf, mBands);
            lastMicEqOn[m]    = mOn;
            lastMicEqMode[m]  = mMode;
            lastMicEqHpf[m]   = mHpf;
            lastMicEqLpf[m]   = mLpf;
            lastMicEqBands[m] = mBands;
        }
    }

    const int compType  = static_cast<int> (loadParam (pCompType));
    const float thresh  = loadParam (pCompThresh);
    const bool scLink   = loadParam (pCompScLink) >= 0.5f;
    const bool scFilter = loadParam (pCompScFilter) >= 0.5f;

    if (force || compType != lastCompType || std::abs (thresh - lastThresh) > 0.02f
        || scLink != lastScLink || scFilter != lastScFilter)
    {
        consoleChain.configureDynamics (compType, thresh, scFilter, scLink);
        lastCompType = compType; lastThresh = thresh;
        lastScLink = scLink; lastScFilter = scFilter;
    }
}

void ShangriLab2077Processor::processSourceVoicingStage (juce::AudioBuffer<float>& buffer, bool roomOn)
{
    if (! roomOn) return;
    sourceVoicing.processBuffer (buffer);
}

void ShangriLab2077Processor::processRoomStage (juce::AudioBuffer<float>& buffer, int modeIdx, bool roomOn, double hostBpm, juce::AudioBuffer<float>* mainTapOut)
{
    if (! roomOn)
    {
        acousticEngine.notifyRoomBypassed();
        if (modeIdx == 0)
            buffer.clear();
        return;
    }

    const bool parOn   = loadParam (pParCompOn) >= 0.5f;
    const int parRoute = static_cast<int> (loadParam (pParCompRoute));

    CyberRoomConfig cfg;
    cfg.modeIdx           = modeIdx;
    cfg.sourceIdx         = static_cast<int> (loadParam (pSource));
    cfg.roomIdx           = static_cast<int> (loadParam (pRoom));
    cfg.freezeOn          = loadParam (pFreezeOn) >= 0.5f;
    cfg.phaseSafe         = loadParam (pPhaseAlign) >= 0.5f;
    cfg.phaseInvert       = false; // Polaridad aplicada globalmente en salida (STAGE ON y OFF)
    cfg.mainStereo        = loadParam (pMainStereo) >= 0.5f;
    cfg.deMudOn           = loadParam (pRoomDeMud) >= 0.5f;
    cfg.mic2HarmMode      = static_cast<int> (loadParam (pMic2HarmMode));
    cfg.mic2Flipped       = loadParam (pMic2Flipped) >= 0.5f;
    cfg.farFlipped        = loadParam (pFarFlipped) >= 0.5f;
    cfg.soloMask          = soloMask.load (std::memory_order_relaxed);
    cfg.pairSpread        = loadParam (pPairSpread);
    cfg.roomAttack        = loadParam (pRoomAttack);
    cfg.roomAirTail       = loadParam (pRoomAirTail);
    cfg.roomParallelCrush = parOn && (parRoute == 1);
    cfg.mainParallelCrush = parOn && (parRoute == 3);
    cfg.roomParallelAmt   = loadParam (pParCompAmt);
    cfg.hostBpm           = hostBpm;
    cfg.delaySync         = loadParam (pDelaySync) >= 0.5f;

    cfg.micX    = { loadParam (pMicX[0]),    loadParam (pMicX[1]),    loadParam (pMicX[2]),    loadParam (pMicX[3]) };
    cfg.micY    = { loadParam (pMicY[0]),    loadParam (pMicY[1]),    loadParam (pMicY[2]),    loadParam (pMicY[3]) };
    cfg.micGain = { loadParam (pMicGain[0]), loadParam (pMicGain[1]), loadParam (pMicGain[2]), loadParam (pMicGain[3]) };

    acousticEngine.processCyberRoom (buffer, cfg, mainTapOut);
}

void ShangriLab2077Processor::processConsoleStage (juce::AudioBuffer<float>& buffer, bool hqMode)
{
    const int order    = static_cast<int> (loadParam (pChainOrder));
    const bool parOn   = loadParam (pParCompOn) >= 0.5f;
    const int parRoute = static_cast<int> (loadParam (pParCompRoute));

    CyberConsoleChain::ChainSettings s;
    s.hqOversampling = hqMode;
    s.routingOrder   = (order == 1 || order == 3 || order == 4) ? 1 : 0;
    s.eqOn           = loadParam (pEqOn) >= 0.5f;
    s.compOn         = loadParam (pCompOn) >= 0.5f;
    s.compMix        = loadParam (pCompMix);
    s.parallelOn     = parOn && (parRoute == 0);
    s.parallelAmount = loadParam (pParCompAmt);
    s.driveMode      = static_cast<int> (loadParam (pDriveMode));
    s.driveAmount    = loadParam (pDriveAmount);

    consoleChain.processBlock (buffer, s);
}

void ShangriLab2077Processor::processCyberFxStage (juce::AudioBuffer<float>& buffer, bool sideOnly)
{
    const bool enabled = loadParam (pCyberFxOn) >= 0.5f;
    const float crush  = loadParam (pBitcrushAmt);
    const float warble = loadParam (pWarbleAmt);

    if (! sideOnly)
    {
        cyberFxMain.processBuffer (buffer, enabled, crush, warble);
        return;
    }

    if (! enabled || (crush <= 0.002f && warble <= 0.002f) || buffer.getNumChannels() < 2)
    {
        cyberFxMain.processBuffer (buffer, false, 0.0f, 0.0f);
        return;
    }

    // Modo Wet Only en Cyber Stage: mantiene el centro mono (Mid/Core) 100% limpio
    // y tritura/warblea el canal estereo ambiental (Side)!
    const int n = buffer.getNumSamples();
    if (sideFxScratch.getNumSamples() < n)
        sideFxScratch.setSize (2, n, false, false, true);

    auto* L  = buffer.getWritePointer (0);
    auto* R  = buffer.getWritePointer (1);
    auto* sL = sideFxScratch.getWritePointer (0);
    auto* sR = sideFxScratch.getWritePointer (1);

    for (int i = 0; i < n; ++i)
    {
        const float side = 0.5f * (L[i] - R[i]);
        sL[i] =  side;
        sR[i] = -side;
    }

    juce::AudioBuffer<float> view (sideFxScratch.getArrayOfWritePointers(), 2, n);
    cyberFxMain.processBuffer (view, true, crush, warble);

    for (int i = 0; i < n; ++i)
    {
        const float mid = 0.5f * (L[i] + R[i]);
        L[i] = mid + sL[i];
        R[i] = mid + sR[i];
    }
}

void ShangriLab2077Processor::processGlitchStage (const juce::AudioBuffer<float>& feedBuffer,
                                                  juce::AudioBuffer<float>& outputBuffer,
                                                  double hostBpm,
                                                  float extraPreDelayMs)
{
    const bool enabled  = loadParam (pChamberOn) >= 0.5f;
    const bool syncOn   = loadParam (pDelaySync) >= 0.5f;
    const int chType    = static_cast<int> (loadParam (pChamberType));
    const float chMix   = loadParam (pChamberMix);
    const float chDec   = loadParam (pChamberDecay);
    const float chPre   = loadParam (pChamberPreDelay);
    const float chWid   = loadParam (pChamberWidth);
    const bool freezeOn   = loadParam (pFreezeOn) >= 0.5f;
    const bool underworld = (static_cast<int> (loadParam (pRoom)) != 0);
    const bool parOn      = loadParam (pParCompOn) >= 0.5f;
    const int  parRoute   = static_cast<int> (loadParam (pParCompRoute));
    const float parAmt    = loadParam (pParCompAmt);

    acousticEngine.processGlitchChamber (feedBuffer, outputBuffer, chamberScratch,
                                         enabled, chType, chMix, chDec, chPre, chWid,
                                         syncOn, hostBpm, extraPreDelayMs, freezeOn, underworld,
                                         parOn && (parRoute == 2), parAmt);
}

void ShangriLab2077Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0) return;

    const bool hqMode = loadParam (pHqMode) >= 0.5f;
    if (hqMode != lastHqMode)
    {
        lastHqMode = hqMode;
        pendingLatencySamples.store (hqMode ? consoleChain.getOversampledLatencySamples() : 0, std::memory_order_relaxed);
        triggerAsyncUpdate();
        isSleeping = false;
        silentSamplesCount = 0;
    }

    // Smart Auto-Sleep detector (-100 dBFS = 1e-5; jamas duerme mientras FREEZE sostiene un pad infinito!)
    const bool freezeActive = (loadParam (pRoomOn) >= 0.5f) && (loadParam (pFreezeOn) >= 0.5f);
    float maxInAbs = 0.0f;
    const int scanCh = std::min (2, buffer.getNumChannels());
    for (int ch = 0; ch < scanCh; ++ch)
    {
        const auto* rPtr = buffer.getReadPointer (ch);
        for (int i = 0; i < numSamples; ++i)
        {
            const float a = std::abs (rPtr[i]);
            if (a > maxInAbs) maxInAbs = a;
        }
    }

    if (maxInAbs > 1.0e-5f || freezeActive || needsFilterRefresh.load (std::memory_order_acquire))
    {
        isSleeping = false;
        silentSamplesCount = 0;
    }

    if (maxInAbs <= 1.0e-5f && ! freezeActive && isSleeping)
    {
        buffer.clear();
        outputVuDb.store (-60.0f, std::memory_order_relaxed);
        consoleChain.clearGr();
        return;
    }

    if (getTotalNumInputChannels() == 1 && buffer.getNumChannels() >= 2)
        buffer.copyFrom (1, 0, buffer, 0, 0, numSamples);

    const float targetInGain = CyberDspFast::fastDbToGain (loadParam (pInputGain));
    smoothedInGain.setTargetValue (targetInGain);
    if (smoothedInGain.isSmoothing() || std::abs (targetInGain - 1.0f) > 1.0e-5f)
        smoothedInGain.applyGain (buffer, numSamples);

    const bool forceRefresh = needsFilterRefresh.exchange (false, std::memory_order_acq_rel);
    updateFiltersAndChain (forceRefresh);

    if (buffer.getNumChannels() >= 2)
    {
        const double hostBpm    = queryHostBpm();
        const int modeIdx       = static_cast<int> (loadParam (pMode));
        const int order         = static_cast<int> (loadParam (pChainOrder));
        const bool roomOn       = loadParam (pRoomOn) >= 0.5f;
        const bool fxOn         = loadParam (pCyberFxOn) >= 0.5f;
        const int  fxRoute      = static_cast<int> (loadParam (pCyberFxRoute)); // 0: Pre, 1: Post, 2: Wet Only
        const float fxCrush     = loadParam (pBitcrushAmt);
        const float fxWarble    = loadParam (pWarbleAmt);
        const bool chamberActive = (loadParam (pChamberOn) >= 0.5f)
                                   && (loadParam (pChamberMix) > 0.001f);

        if (chamberActive && (dryTapBuffer.getNumChannels() < 2 || dryTapBuffer.getNumSamples() < numSamples))
            dryTapBuffer.setSize (2, numSamples, false, false, true);


        // En Cyber Stage con Stage ON, Glitch & Shimmer se alimenta del tap limpio de 1:CORE
        // (post-EQ/Comp/Drive + nivel/distancia/solo de 1:CORE, sin barro de los atriles 2/3/4).
        // En Reverb 100% Wet o con Stage OFF, se alimenta del tap post-EQ/Comp directo.
        const bool useCoreMainTap = chamberActive && roomOn && (modeIdx == 1);

        auto applyChamberWetOnlyFx = [&] ()
        {
            if (! chamberActive)
            {
                cyberFxChamber.processBuffer (dryTapBuffer, false, 0.0f, 0.0f);
                return;
            }
            if (fxOn && fxRoute == 2)
            {
                juce::AudioBuffer<float> feedView (dryTapBuffer.getArrayOfWritePointers(), 2, numSamples);
                cyberFxChamber.processBuffer (feedView, true, fxCrush, fxWarble);
            }
            else
            {
                cyberFxChamber.processBuffer (dryTapBuffer, false, 0.0f, 0.0f);
            }
        };

        auto copyToChamberFeed = [&] (const juce::AudioBuffer<float>& src)
        {
            if (! chamberActive) return;
            dryTapBuffer.copyFrom (0, 0, src, 0, 0, numSamples);
            dryTapBuffer.copyFrom (1, 0, src, 1, 0, numSamples);
        };

        if (order == 0 || order == 1) // EQ/Comp -> Stage / FX
        {
            processConsoleStage (buffer, hqMode);
            if (fxRoute == 0) processCyberFxStage (buffer, false);
            processSourceVoicingStage (buffer, roomOn);
            if (! useCoreMainTap) copyToChamberFeed (buffer);
            processRoomStage (buffer, modeIdx, roomOn, hostBpm, useCoreMainTap ? &dryTapBuffer : nullptr);
            applyChamberWetOnlyFx();
            if (fxRoute == 2) processCyberFxStage (buffer, modeIdx == 1);
            processGlitchStage (dryTapBuffer, buffer, hostBpm, 0.0f);
            if (fxRoute == 1) processCyberFxStage (buffer, false);
        }
        else if (order == 2 || order == 3) // Stage -> EQ/Comp -> FX
        {
            if (fxRoute == 0) processCyberFxStage (buffer, false);
            processSourceVoicingStage (buffer, roomOn);
            processRoomStage (buffer, modeIdx, roomOn, hostBpm, nullptr);
            if (fxRoute == 2) processCyberFxStage (buffer, modeIdx == 1);
            processConsoleStage (buffer, hqMode);
            copyToChamberFeed (buffer);
            applyChamberWetOnlyFx();
            processGlitchStage (dryTapBuffer, buffer, hostBpm, 0.0f);
            if (fxRoute == 1) processCyberFxStage (buffer, false);
        }
        else // 4: Stage / FX -> Comp-EQ
        {
            if (fxRoute == 0) processCyberFxStage (buffer, false);
            processSourceVoicingStage (buffer, roomOn);
            if (! useCoreMainTap) copyToChamberFeed (buffer);
            processRoomStage (buffer, modeIdx, roomOn, hostBpm, useCoreMainTap ? &dryTapBuffer : nullptr);
            applyChamberWetOnlyFx();
            if (fxRoute == 2) processCyberFxStage (buffer, modeIdx == 1);
            processGlitchStage (dryTapBuffer, buffer, hostBpm, 0.0f);
            if (fxRoute == 1) processCyberFxStage (buffer, false);
            processConsoleStage (buffer, hqMode);
        }
    }

    const float targetOutGain = CyberDspFast::fastDbToGain (loadParam (pOutputGain));
    smoothedOutGain.setTargetValue (targetOutGain);
    if (smoothedOutGain.isSmoothing() || std::abs (targetOutGain - 1.0f) > 1.0e-5f)
        smoothedOutGain.applyGain (buffer, numSamples);

    // Master Soft-Ceiling (-0.3 dBFS) + medicion RMS fusionados en 1 sola pasada
    constexpr float softThresh  = 0.89125f;
    constexpr float softCeiling = 0.96605f;
    constexpr float softHead    = softCeiling - softThresh;
    constexpr float invSoftHead = 1.0f / softHead;

    const int numCh = std::min (2, buffer.getNumChannels());
    float sumSqL = 0.0f, sumSqR = 0.0f, maxOutAbs = 0.0f;
    const bool  doMonoCheck  = monoCheckAtomic.load (std::memory_order_relaxed);
    const float polaritySign = (loadParam (pPhaseInvert) >= 0.5f) ? -1.0f : 1.0f;

    if (numCh == 2)
    {
        auto* dataL = buffer.getWritePointer (0);
        auto* dataR = buffer.getWritePointer (1);
        for (int i = 0; i < numSamples; ++i)
        {
            float xL = dataL[i] * polaritySign;
            const float axL = std::abs (xL);
            if (axL > softThresh)
            {
                const float sh = softThresh + softHead * CyberDspFast::fastTanh ((axL - softThresh) * invSoftHead);
                xL = (xL >= 0.0f) ? sh : -sh;
            }

            float xR = dataR[i] * polaritySign;
            const float axR = std::abs (xR);
            if (axR > softThresh)
            {
                const float sh = softThresh + softHead * CyberDspFast::fastTanh ((axR - softThresh) * invSoftHead);
                xR = (xR >= 0.0f) ? sh : -sh;
            }

            if (doMonoCheck)
            {
                const float mono = 0.5f * (xL + xR);
                xL = mono;
                xR = mono;
            }

            dataL[i] = xL;
            dataR[i] = xR;

            const float oL = std::abs (xL), oR = std::abs (xR);
            if (oL > maxOutAbs) maxOutAbs = oL;
            if (oR > maxOutAbs) maxOutAbs = oR;
            sumSqL += xL * xL;
            sumSqR += xR * xR;
        }
    }
    else if (numCh == 1)
    {
        auto* dataL = buffer.getWritePointer (0);
        for (int i = 0; i < numSamples; ++i)
        {
            float xL = dataL[i] * polaritySign;
            const float axL = std::abs (xL);
            if (axL > softThresh)
            {
                const float sh = softThresh + softHead * CyberDspFast::fastTanh ((axL - softThresh) * invSoftHead);
                xL = (xL >= 0.0f) ? sh : -sh;
            }
            dataL[i] = xL;
            const float oL = std::abs (xL);
            if (oL > maxOutAbs) maxOutAbs = oL;
            sumSqL += xL * xL;
        }
    }

    const float invN = 1.0f / static_cast<float> (numSamples);
    const float rms  = (numCh == 2)
        ? 0.5f * (std::sqrt (sumSqL * invN) + std::sqrt (sumSqR * invN))
        : std::sqrt (sumSqL * invN);
    outputVuDb.store (CyberDspFast::fastGainToDb (rms + 1e-6f), std::memory_order_relaxed);

    if (maxInAbs <= 1.0e-5f && maxOutAbs <= 1.5e-5f && ! freezeActive)
    {
        silentSamplesCount += numSamples;
        if (silentSamplesCount >= static_cast<int> (currentSampleRate * 1.2))
            isSleeping = true;
    }
    else
    {
        silentSamplesCount = 0;
    }
}

juce::AudioProcessorEditor* ShangriLab2077Processor::createEditor()
{
    return new ShangriLab2077Editor (*this);
}

void ShangriLab2077Processor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void ShangriLab2077Processor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState (getXmlFromBinary (data, sizeInBytes));
    if (xmlState && xmlState->hasTagName (apvts.state.getType()))
    {
        apvts.replaceState (juce::ValueTree::fromXml (*xmlState));

        const juce::String irPath = apvts.state.getProperty ("customIRPath").toString();
        if (irPath.isNotEmpty())
        {
            const juce::File irFile (irPath);
            if (irFile.existsAsFile())
                acousticEngine.loadCustomIR (irFile);
        }

        monoCheckAtomic.store (static_cast<bool> (apvts.state.getProperty ("monoCheck", false)), std::memory_order_relaxed);
        abInitialized = false;
        activeAbSlot  = 0;

        stateRevision.fetch_add (1, std::memory_order_relaxed);
        needsFilterRefresh.store (true, std::memory_order_release);
    }
}

void ShangriLab2077Processor::selectAbSlot (int slotIdx)
{
    const int target = (slotIdx == 1) ? 1 : 0;
    if (! abInitialized)
    {
        abSlots[0] = apvts.copyState();
        abSlots[1] = apvts.copyState();
        abInitialized = true;
    }

    if (target == activeAbSlot)
        return;

    const auto curScale = apvts.state.getProperty ("uiScale", 1.0);
    const auto curView  = apvts.state.getProperty ("viewMode", 1);
    const auto curMono  = apvts.state.getProperty ("monoCheck", false);
    const auto curLock  = apvts.state.getProperty ("ioLock", false);

    abSlots[static_cast<size_t> (activeAbSlot)] = apvts.copyState();
    activeAbSlot = target;

    auto nextState = abSlots[static_cast<size_t> (activeAbSlot)].createCopy();
    if (nextState.isValid())
    {
        nextState.setProperty ("uiScale",   curScale, nullptr);
        nextState.setProperty ("viewMode",  curView,  nullptr);
        nextState.setProperty ("monoCheck", curMono,  nullptr);
        nextState.setProperty ("ioLock",    curLock,  nullptr);
        apvts.replaceState (nextState);

        const juce::String irPath = apvts.state.getProperty ("customIRPath").toString();
        if (irPath.isNotEmpty())
        {
            const juce::File irFile (irPath);
            if (irFile.existsAsFile())
                acousticEngine.loadCustomIR (irFile);
        }
        stateRevision.fetch_add (1, std::memory_order_relaxed);
        needsFilterRefresh.store (true, std::memory_order_release);
    }
}

void ShangriLab2077Processor::copyActiveAbToOther()
{
    if (! abInitialized)
    {
        abSlots[0] = apvts.copyState();
        abSlots[1] = apvts.copyState();
        abInitialized = true;
    }
    const int other = 1 - activeAbSlot;
    abSlots[static_cast<size_t> (other)] = apvts.copyState();
}

juce::File ShangriLab2077Processor::getPresetsRootFolder()
{
#if JUCE_MAC
    auto root = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                    .getChildFile ("Library/Audio/Presets/Ben Bocaz Audio/Shangri-Lab 2077");
#else
    auto root = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                    .getChildFile ("Ben Bocaz Audio/Shangri-Lab 2077/Presets");
#endif
    return root;
}

bool ShangriLab2077Processor::savePresetToFile (const juce::File& file)
{
    auto state = apvts.copyState();
    state.removeProperty ("uiScale", nullptr);
    state.removeProperty ("viewMode", nullptr);
    state.removeProperty ("monoCheck", nullptr);
    state.removeProperty ("ioLock", nullptr);
    state.removeProperty ("currentPreset", nullptr);
    state.removeProperty ("currentPresetPath", nullptr);
    state.setProperty ("pluginName", "Shangri-Lab 2077", nullptr);
    state.setProperty ("presetFormatVersion", 2, nullptr);

    if (auto xml = state.createXml())
    {
        file.getParentDirectory().createDirectory();
        return xml->writeTo (file);
    }
    return false;
}

bool ShangriLab2077Processor::loadPresetFromFile (const juce::File& file, bool keepIoGains)
{
    if (! file.existsAsFile()) return false;
    auto xml = juce::XmlDocument::parse (file);
    if (! xml || ! xml->hasTagName (apvts.state.getType()))
        return false;

    const float savedIn  = loadParam (pInputGain);
    const float savedOut = loadParam (pOutputGain);
    const auto  curScale = apvts.state.getProperty ("uiScale", 1.0);
    const auto  curView  = apvts.state.getProperty ("viewMode", 1);
    const auto  curMono  = apvts.state.getProperty ("monoCheck", false);
    const auto  curLock  = apvts.state.getProperty ("ioLock", false);
    const auto  curSnap  = apvts.state.getProperty ("snapCenter", true);

    auto nextState = juce::ValueTree::fromXml (*xml);
    nextState.setProperty ("uiScale",   curScale, nullptr);
    nextState.setProperty ("viewMode",  curView,  nullptr);
    nextState.setProperty ("monoCheck", curMono,  nullptr);
    nextState.setProperty ("ioLock",    curLock,  nullptr);
    if (! nextState.hasProperty ("snapCenter"))
        nextState.setProperty ("snapCenter", curSnap, nullptr);
    nextState.setProperty ("currentPresetPath", file.getFullPathName(), nullptr);

    apvts.replaceState (nextState);

    if (keepIoGains)
    {
        if (auto* pIn = apvts.getParameter ("inputGain"))
            pIn->setValueNotifyingHost (pIn->convertTo0to1 (savedIn));
        if (auto* pOut = apvts.getParameter ("outputGain"))
            pOut->setValueNotifyingHost (pOut->convertTo0to1 (savedOut));
    }

    const juce::String irPath = apvts.state.getProperty ("customIRPath").toString();
    if (irPath.isNotEmpty())
    {
        const juce::File irFile (irPath);
        if (irFile.existsAsFile())
            acousticEngine.loadCustomIR (irFile);
    }

    stateRevision.fetch_add (1, std::memory_order_relaxed);
    needsFilterRefresh.store (true, std::memory_order_release);
    return true;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ShangriLab2077Processor();
}
