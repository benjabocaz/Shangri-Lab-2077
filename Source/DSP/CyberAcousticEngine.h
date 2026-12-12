#pragma once
#include <juce_dsp/juce_dsp.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "CyberModules.h"
#include <array>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <memory>

//==============================================================================
// Filtro All-Pass de 1er Orden (Decorrelacion de fase transparente)
//==============================================================================
class CyberAllPass1
{
public:
    void prepare (double sampleRate, float freqHz)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float f = std::clamp (freqHz, 40.0f, static_cast<float> (sr * 0.42));
        const float t = std::tan (juce::MathConstants<float>::pi * f / static_cast<float> (sr));
        coeff = (t - 1.0f) / (t + 1.0f);
        reset();
    }

    void reset() { z1 = 0.0f; }

    inline float processSample (float x) noexcept
    {
        const float y = coeff * x + z1;
        z1 = x - coeff * y;
        return y;
    }

private:
    float coeff = 0.0f;
    float z1 = 0.0f;
};

//==============================================================================
// Difusor All-Pass Estereo Contiguo + Limpieza Progresiva en Bypass
//==============================================================================
template <int NumStages>
class CyberStereoDiffuserN
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        static constexpr std::array<float, 4> delayMsL { 4.3f, 7.1f, 11.3f, 16.7f };
        static constexpr std::array<float, 4> delayMsR { 4.7f, 7.9f, 12.1f, 17.9f };

        size_t total = 0;
        for (size_t s = 0; s < static_cast<size_t> (NumStages); ++s)
        {
            lenL[s] = std::max<size_t> (16, static_cast<size_t> (delayMsL[s] * 0.001f * static_cast<float> (sr)));
            lenR[s] = std::max<size_t> (16, static_cast<size_t> (delayMsR[s] * 0.001f * static_cast<float> (sr)));
            offL[s] = total; total += lenL[s];
            offR[s] = total; total += lenR[s];
        }
        storage.assign (total, 0.0f);
        posL.fill (0);
        posR.fill (0);
        clearCursor = storage.size();
    }

    void reset()
    {
        std::fill (storage.begin(), storage.end(), 0.0f);
        posL.fill (0);
        posR.fill (0);
        clearCursor = storage.size();
    }

    void beginProgressiveClear() noexcept { posL.fill (0); posR.fill (0); clearCursor = 0; }

    void stepProgressiveClear (size_t maxFloats) noexcept
    {
        if (clearCursor >= storage.size()) return;
        const size_t count = std::min (maxFloats, storage.size() - clearCursor);
        std::memset (storage.data() + clearCursor, 0, count * sizeof (float));
        clearCursor += count;
    }

    void ensureCleared() noexcept
    {
        if (clearCursor < storage.size())
        {
            std::memset (storage.data() + clearCursor, 0, (storage.size() - clearCursor) * sizeof (float));
            clearCursor = storage.size();
        }
    }

    inline void processStereo (float& l, float& r, float diffusion) noexcept
    {
        const float g = std::clamp (diffusion, 0.0f, 0.72f);
        if (g < 0.005f) return;

        float* base = storage.data();
        for (size_t s = 0; s < static_cast<size_t> (NumStages); ++s)
        {
            float* bL = base + offL[s];
            const size_t pL = posL[s];
            const float dL = bL[pL];
            const float vL = l - g * dL;
            bL[pL] = vL;
            l = dL + g * vL;
            posL[s] = (pL + 1 < lenL[s]) ? (pL + 1) : 0;

            float* bR = base + offR[s];
            const size_t pR = posR[s];
            const float dR = bR[pR];
            const float vR = r - g * dR;
            bR[pR] = vR;
            r = dR + g * vR;
            posR[s] = (pR + 1 < lenR[s]) ? (pR + 1) : 0;
        }
    }

    inline void processStereoBlock (float* L, float* R, int numSamples, float diffusion) noexcept
    {
        const float g = std::clamp (diffusion, 0.0f, 0.72f);
        if (g < 0.005f || numSamples <= 0) return;

        float* base = storage.data();
        for (size_t s = 0; s < static_cast<size_t> (NumStages); ++s)
        {
            float* bL = base + offL[s];
            const size_t lLen = lenL[s];
            size_t pL = posL[s];
            for (int i = 0; i < numSamples; ++i)
            {
                const float x  = L[i];
                const float dL = bL[pL];
                const float vL = x - g * dL;
                bL[pL] = vL;
                L[i] = dL + g * vL;
                if (++pL >= lLen) pL = 0;
            }
            posL[s] = pL;

            float* bR = base + offR[s];
            const size_t rLen = lenR[s];
            size_t pR = posR[s];
            for (int i = 0; i < numSamples; ++i)
            {
                const float x  = R[i];
                const float dR = bR[pR];
                const float vR = x - g * dR;
                bR[pR] = vR;
                R[i] = dR + g * vR;
                if (++pR >= rLen) pR = 0;
            }
            posR[s] = pR;
        }
    }

private:
    double sr = 44100.0;
    std::vector<float> storage;
    std::array<size_t, NumStages> offL {}, offR {}, lenL {}, lenR {}, posL {}, posR {};
    size_t clearCursor = 0;
};

//==============================================================================
// Hadamard FDN de 8 Lineas Vectorizado en SIMD4 (Apple NEON / x86 SSE)
// + Motor FREEZE infinito sin clicks (crossfade suave 25 ms + hold sin perdidas)
// + Buffers ajustados por linea (~192 KB @ 48 kHz, L1/L2 friendly)
//==============================================================================
class CyberHadamardFDN
{
public:
    static constexpr int NumLines = 8;

    void prepare (double sampleRate,
                  const std::array<float, NumLines>& maxDelayMsPerLine = { 46.0f, 56.0f, 68.0f, 80.0f, 94.0f, 110.0f, 126.0f, 144.0f })
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);

        size_t total = 0;
        for (size_t i = 0; i < NumLines; ++i)
        {
            const size_t needed = std::max<size_t> (128, static_cast<size_t> (sr * static_cast<double> (maxDelayMsPerLine[i]) * 0.001) + 32);
            size_t bSize = 1;
            while (bSize < needed) bSize <<= 1;

            lineOffset[i] = total;
            lineSize[i]   = bSize;
            lineMask[i]   = bSize - 1;
            total += bSize;

            lfoInc[i] = juce::MathConstants<float>::twoPi * lfoRates[i] / fs;
        }

        storage.assign (total, 0.0f);
        dcCoeff     = std::exp (-juce::MathConstants<float>::twoPi * 22.0f / fs);
        freezeCoeff = 1.0f - std::exp (-1.0f / (0.025f * fs));
        reset();
    }

    void reset()
    {
        std::fill (storage.begin(), storage.end(), 0.0f);
        resetScalarStates();
        clearCursor = storage.size();
    }

    void beginProgressiveClear() noexcept
    {
        resetScalarStates();
        clearCursor = 0;
    }

    void stepProgressiveClear (size_t maxFloats) noexcept
    {
        if (clearCursor >= storage.size()) return;
        const size_t count = std::min (maxFloats, storage.size() - clearCursor);
        std::memset (storage.data() + clearCursor, 0, count * sizeof (float));
        clearCursor += count;
    }

    void ensureCleared() noexcept
    {
        if (clearCursor < storage.size())
        {
            std::memset (storage.data() + clearCursor, 0, (storage.size() - clearCursor) * sizeof (float));
            clearCursor = storage.size();
        }
    }

    void setProfile (const std::array<float, NumLines>& delayMs, float rt60Seconds,
                     float dampingAmount44k, float modDepthMs, float lowDecayCutHz = 110.0f)
    {
        const float fs = static_cast<float> (sr);
        rt60 = std::clamp (rt60Seconds, 0.18f, 9.5f);

        const float damp44 = std::clamp (dampingAmount44k, 0.04f, 0.88f);
        damp = std::pow (damp44, 44100.0f / fs);
        modDepthSamples = modDepthMs * 0.001f * fs;

        const float cutHz = std::clamp (lowDecayCutHz, 20.0f, 450.0f);
        hpCoeff = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * cutHz / fs);

        for (size_t i = 0; i < NumLines; ++i)
        {
            const float maxAllowed = static_cast<float> (lineSize[i] > 64 ? (lineSize[i] - 48) : 32);
            baseDelaySamples[i] = std::clamp (delayMs[i] * 0.001f * fs, 32.0f, maxAllowed);
            const float delaySec = baseDelaySamples[i] / fs;
            lineGain[i] = std::min (0.992f, std::pow (10.0f, -3.0f * delaySec / rt60));
        }
    }

    inline void processStereo (float inL, float inR, float& outL, float& outR, bool freezeOn = false) noexcept
    {
        using F4 = Simd4::Float4;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;

        const float targetFrz = freezeOn ? 1.0f : 0.0f;
        smFreeze += freezeCoeff * (targetFrz - smFreeze);
        if (std::abs (targetFrz - smFreeze) < 1.0e-5f) smFreeze = targetFrz;

        const float invFrz    = 1.0f - smFreeze;
        const float effDamp   = damp * invFrz;
        const float effHpSub  = -0.30f * invFrz;

        const F4 twoPiV       = F4::set1 (twoPi);
        const F4 modDepthV    = F4::set1 (modDepthSamples * (1.0f - 0.55f * smFreeze));
        const F4 dampV        = F4::set1 (effDamp);
        const F4 oneMinusDamp = F4::set1 (1.0f - effDamp);
        const F4 hpCoeffV     = F4::set1 (hpCoeff);
        const F4 hpSubV       = F4::set1 (effHpSub);
        const F4 dcCoeffV     = F4::set1 (dcCoeff);
        const F4 frzV         = F4::set1 (smFreeze);
        const F4 invFrzV      = F4::set1 (invFrz);
        const F4 holdGainV    = F4::set1 (0.99985f);

        // 1. 8 LFOs en 2 registros SIMD4
        F4 ph0 = F4::add (F4::load (lfoPhase.data()),     F4::load (lfoInc.data()));
        F4 ph1 = F4::add (F4::load (lfoPhase.data() + 4), F4::load (lfoInc.data() + 4));
        ph0 = F4::selectGe (ph0, twoPiV, F4::sub (ph0, twoPiV), ph0);
        ph1 = F4::selectGe (ph1, twoPiV, F4::sub (ph1, twoPiV), ph1);
        ph0.store (lfoPhase.data());
        ph1.store (lfoPhase.data() + 4);

        const F4 d0V = F4::fma (Simd4::fastSin4 (ph0), modDepthV, F4::load (baseDelaySamples.data()));
        const F4 d1V = F4::fma (Simd4::fastSin4 (ph1), modDepthV, F4::load (baseDelaySamples.data() + 4));

        alignas(16) float dArr[NumLines];
        d0V.store (dArr);
        d1V.store (dArr + 4);

        // 2. Lectura interpolada de las 8 lineas contiguas
        alignas(16) float s0Arr[NumLines], s1Arr[NumLines], fracArr[NumLines];
        const float* basePtr = storage.data();
        const size_t wp = writePos;

        for (size_t i = 0; i < NumLines; ++i)
        {
            const float d = dArr[i];
            const auto dInt = static_cast<size_t> (d);
            fracArr[i] = d - static_cast<float> (dInt);
            const size_t m = lineMask[i];
            const float* line = basePtr + lineOffset[i];
            const size_t idx0 = (wp - dInt) & m;
            const size_t idx1 = (idx0 - 1) & m;
            s0Arr[i] = line[idx0];
            s1Arr[i] = line[idx1];
        }

        const F4 frac0 = F4::load (fracArr);
        const F4 frac1 = F4::load (fracArr + 4);
        const F4 samp0 = F4::fma (frac0, F4::sub (F4::load (s1Arr),     F4::load (s0Arr)),     F4::load (s0Arr));
        const F4 samp1 = F4::fma (frac1, F4::sub (F4::load (s1Arr + 4), F4::load (s0Arr + 4)), F4::load (s0Arr + 4));

        // 3. Damping + Low-Decay HP + DC Blocker + Ganancia RT60/Freeze en SIMD4
        F4 lp0 = F4::fma (samp0, oneMinusDamp, F4::mul (F4::load (lpState.data()),     dampV));
        F4 lp1 = F4::fma (samp1, oneMinusDamp, F4::mul (F4::load (lpState.data() + 4), dampV));
        lp0.store (lpState.data());
        lp1.store (lpState.data() + 4);

        F4 hp0 = F4::load (hpState.data());
        F4 hp1 = F4::load (hpState.data() + 4);
        hp0 = F4::fma (hpCoeffV, F4::sub (lp0, hp0), hp0);
        hp1 = F4::fma (hpCoeffV, F4::sub (lp1, hp1), hp1);
        hp0.store (hpState.data());
        hp1.store (hpState.data() + 4);

        const F4 sh0 = F4::fma (hpSubV, hp0, lp0);
        const F4 sh1 = F4::fma (hpSubV, hp1, lp1);

        const F4 dc0 = F4::fma (dcCoeffV, F4::load (dcOut.data()),     F4::sub (sh0, F4::load (dcIn.data())));
        const F4 dc1 = F4::fma (dcCoeffV, F4::load (dcOut.data() + 4), F4::sub (sh1, F4::load (dcIn.data() + 4)));
        sh0.store (dcIn.data());
        sh1.store (dcIn.data() + 4);
        dc0.store (dcOut.data());
        dc1.store (dcOut.data() + 4);

        const F4 g0 = F4::fma (frzV, holdGainV, F4::mul (F4::load (lineGain.data()),     invFrzV));
        const F4 g1 = F4::fma (frzV, holdGainV, F4::mul (F4::load (lineGain.data() + 4), invFrzV));

        const F4 del0 = F4::mul (dc0, g0);
        const F4 del1 = F4::mul (dc1, g1);

        // 4. Matriz Hadamard 8x8 ortogonal en SIMD4
        const F4 b0   = hadamard4 (del0);
        const F4 b1   = hadamard4 (del1);
        const F4 norm = F4::set1 (0.35355339059f);
        const F4 mix0 = F4::mul (F4::add (b0, b1), norm);
        const F4 mix1 = F4::mul (F4::sub (b0, b1), norm);

        const float sL = inL * 0.35f * invFrz;
        const float sR = inR * 0.35f * invFrz;
        const F4 wr0 = F4::add (mix0, F4::set ( sL,  sR,  sR,  sL));
        const F4 wr1 = F4::add (mix1, F4::set (-sL, -sR, -sR, -sL));

        alignas(16) float wrArr[NumLines];
        wr0.store (wrArr);
        wr1.store (wrArr + 4);

        float* wBase = storage.data();
        if (smFreeze > 0.01f)
        {
            for (size_t i = 0; i < NumLines; ++i)
            {
                float v = wrArr[i];
                if (std::abs (v) > 1.1f)
                    v = CyberDspFast::fastTanh (v * 0.85f) / 0.85f;
                wBase[lineOffset[i] + (wp & lineMask[i])] = v;
            }
        }
        else
        {
            for (size_t i = 0; i < NumLines; ++i)
                wBase[lineOffset[i] + (wp & lineMask[i])] = wrArr[i];
        }

        writePos = wp + 1;

        alignas(16) float delArr[NumLines];
        del0.store (delArr);
        del1.store (delArr + 4);

        outL = 0.32f * (delArr[0] - delArr[3] + delArr[5] - delArr[6]);
        outR = 0.32f * (delArr[1] - delArr[2] + delArr[4] - delArr[7]);
    }

    // Procesamiento por bloque de 64 muestras en registros SIMD4 + Hermite 4-pt (preserva aire >10 kHz!)
    inline void processBlock (const float* inLBuf, const float* inRBuf,
                              float* outLBuf, float* outRBuf, int numSamples, bool freezeOn = false) noexcept
    {
        if (numSamples <= 0) return;

        using F4 = Simd4::Float4;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        const F4 twoPiV    = F4::set1 (twoPi);
        const F4 hpCoeffV  = F4::set1 (hpCoeff);
        const F4 dcCoeffV  = F4::set1 (dcCoeff);
        const F4 holdGainV = F4::set1 (0.99985f);
        const F4 normV     = F4::set1 (0.35355339059f);

        const F4 inc0   = F4::load (lfoInc.data());
        const F4 inc1   = F4::load (lfoInc.data() + 4);
        const F4 baseD0 = F4::load (baseDelaySamples.data());
        const F4 baseD1 = F4::load (baseDelaySamples.data() + 4);
        const F4 gain0  = F4::load (lineGain.data());
        const F4 gain1  = F4::load (lineGain.data() + 4);

        F4 ph0  = F4::load (lfoPhase.data());
        F4 ph1  = F4::load (lfoPhase.data() + 4);
        F4 lp0  = F4::load (lpState.data());
        F4 lp1  = F4::load (lpState.data() + 4);
        F4 hp0  = F4::load (hpState.data());
        F4 hp1  = F4::load (hpState.data() + 4);
        F4 dcI0 = F4::load (dcIn.data());
        F4 dcI1 = F4::load (dcIn.data() + 4);
        F4 dcO0 = F4::load (dcOut.data());
        F4 dcO1 = F4::load (dcOut.data() + 4);

        float* basePtr = storage.data();
        size_t wp = writePos;
        float lSmFrz = smFreeze;
        const float targetFrz = freezeOn ? 1.0f : 0.0f;
        const float lFrzC = freezeCoeff;
        const float lDamp = damp;
        const float lModD = modDepthSamples;

        alignas(16) float dArr[NumLines], sm1Arr[NumLines], s0Arr[NumLines], s1Arr[NumLines], s2Arr[NumLines], fracArr[NumLines];
        alignas(16) float wrArr[NumLines], delArr[NumLines];

        for (int n = 0; n < numSamples; ++n)
        {
            lSmFrz += lFrzC * (targetFrz - lSmFrz);
            if (std::abs (targetFrz - lSmFrz) < 1.0e-5f) lSmFrz = targetFrz;

            const float invFrz   = 1.0f - lSmFrz;
            const float effDamp  = lDamp * invFrz;
            const F4 dampV       = F4::set1 (effDamp);
            const F4 oneMinDamp  = F4::set1 (1.0f - effDamp);
            const F4 hpSubV      = F4::set1 (-0.30f * invFrz);
            const F4 modDepthV   = F4::set1 (lModD * (1.0f - 0.55f * lSmFrz));
            const F4 frzV        = F4::set1 (lSmFrz);
            const F4 invFrzV     = F4::set1 (invFrz);

            ph0 = F4::add (ph0, inc0);
            ph1 = F4::add (ph1, inc1);
            ph0 = F4::selectGe (ph0, twoPiV, F4::sub (ph0, twoPiV), ph0);
            ph1 = F4::selectGe (ph1, twoPiV, F4::sub (ph1, twoPiV), ph1);

            F4::fma (Simd4::fastSin4 (ph0), modDepthV, baseD0).store (dArr);
            F4::fma (Simd4::fastSin4 (ph1), modDepthV, baseD1).store (dArr + 4);

            for (size_t i = 0; i < NumLines; ++i)
            {
                const float d = std::max (2.0f, dArr[i]);
                const auto dInt = static_cast<size_t> (d);
                fracArr[i] = d - static_cast<float> (dInt);
                const size_t m = lineMask[i];
                const float* line = basePtr + lineOffset[i];
                const size_t idx0  = (wp - dInt) & m;
                const size_t idxM1 = (idx0 + 1) & m;
                const size_t idx1  = (idx0 - 1) & m;
                const size_t idx2  = (idx1 - 1) & m;
                sm1Arr[i] = line[idxM1];
                s0Arr[i]  = line[idx0];
                s1Arr[i]  = line[idx1];
                s2Arr[i]  = line[idx2];
            }

            const F4 samp0 = hermite4 (F4::load (sm1Arr),     F4::load (s0Arr),     F4::load (s1Arr),     F4::load (s2Arr),     F4::load (fracArr));
            const F4 samp1 = hermite4 (F4::load (sm1Arr + 4), F4::load (s0Arr + 4), F4::load (s1Arr + 4), F4::load (s2Arr + 4), F4::load (fracArr + 4));

            lp0 = F4::fma (samp0, oneMinDamp, F4::mul (lp0, dampV));
            lp1 = F4::fma (samp1, oneMinDamp, F4::mul (lp1, dampV));

            hp0 = F4::fma (hpCoeffV, F4::sub (lp0, hp0), hp0);
            hp1 = F4::fma (hpCoeffV, F4::sub (lp1, hp1), hp1);

            const F4 sh0 = F4::fma (hpSubV, hp0, lp0);
            const F4 sh1 = F4::fma (hpSubV, hp1, lp1);

            dcO0 = F4::fma (dcCoeffV, dcO0, F4::sub (sh0, dcI0));
            dcO1 = F4::fma (dcCoeffV, dcO1, F4::sub (sh1, dcI1));
            dcI0 = sh0;
            dcI1 = sh1;

            const F4 g0   = F4::fma (frzV, holdGainV, F4::mul (gain0, invFrzV));
            const F4 g1   = F4::fma (frzV, holdGainV, F4::mul (gain1, invFrzV));
            const F4 del0 = F4::mul (dcO0, g0);
            const F4 del1 = F4::mul (dcO1, g1);

            const F4 b0   = hadamard4 (del0);
            const F4 b1   = hadamard4 (del1);
            const F4 mix0 = F4::mul (F4::add (b0, b1), normV);
            const F4 mix1 = F4::mul (F4::sub (b0, b1), normV);

            const float sL = inLBuf[n] * 0.35f * invFrz;
            const float sR = inRBuf[n] * 0.35f * invFrz;
            F4::add (mix0, F4::set ( sL,  sR,  sR,  sL)).store (wrArr);
            F4::add (mix1, F4::set (-sL, -sR, -sR, -sL)).store (wrArr + 4);

            if (lSmFrz > 0.01f)
            {
                for (size_t i = 0; i < NumLines; ++i)
                {
                    float v = wrArr[i];
                    if (std::abs (v) > 1.1f)
                        v = CyberDspFast::fastTanh (v * 0.85f) / 0.85f;
                    basePtr[lineOffset[i] + (wp & lineMask[i])] = v;
                }
            }
            else
            {
                for (size_t i = 0; i < NumLines; ++i)
                    basePtr[lineOffset[i] + (wp & lineMask[i])] = wrArr[i];
            }

            ++wp;

            del0.store (delArr);
            del1.store (delArr + 4);
            outLBuf[n] = 0.32f * (delArr[0] - delArr[3] + delArr[5] - delArr[6]);
            outRBuf[n] = 0.32f * (delArr[1] - delArr[2] + delArr[4] - delArr[7]);
        }

        ph0.store  (lfoPhase.data()); ph1.store  (lfoPhase.data() + 4);
        lp0.store  (lpState.data());  lp1.store  (lpState.data() + 4);
        hp0.store  (hpState.data());  hp1.store  (hpState.data() + 4);
        dcI0.store (dcIn.data());     dcI1.store (dcIn.data() + 4);
        dcO0.store (dcOut.data());    dcO1.store (dcOut.data() + 4);
        writePos = wp;
        smFreeze = lSmFrz;
    }

private:
    static inline Simd4::Float4 hermite4 (Simd4::Float4 ym1, Simd4::Float4 y0,
                                          Simd4::Float4 y1,  Simd4::Float4 y2,
                                          Simd4::Float4 t) noexcept
    {
        using F4 = Simd4::Float4;
        const F4 half = F4::set1 (0.5f);
        const F4 c1   = F4::mul (half, F4::sub (y1, ym1));
        const F4 c2   = F4::sub (F4::fma (F4::set1 (2.0f), y1, F4::sub (ym1, F4::mul (F4::set1 (2.5f), y0))),
                                 F4::mul (half, y2));
        const F4 c3   = F4::fma (F4::set1 (1.5f), F4::sub (y0, y1),
                                 F4::mul (half, F4::sub (y2, ym1)));
        return F4::fma (F4::fma (F4::fma (c3, t, c2), t, c1), t, y0);
    }

    static inline Simd4::Float4 hadamard4 (Simd4::Float4 x) noexcept
    {
        using F4 = Simd4::Float4;
        const F4 sign1 = F4::set (1.0f, -1.0f, 1.0f, -1.0f);
        const F4 sign2 = F4::set (1.0f,  1.0f, -1.0f, -1.0f);

    #if defined(__aarch64__)
        const F4 xe { vtrn1q_f32 (x.v, x.v) };
        const F4 xo { vtrn2q_f32 (x.v, x.v) };
        const F4 a = F4::fma (xo, sign1, xe);
        const F4 lo { vcombine_f32 (vget_low_f32  (a.v), vget_low_f32  (a.v)) };
        const F4 hi { vcombine_f32 (vget_high_f32 (a.v), vget_high_f32 (a.v)) };
        return F4::fma (hi, sign2, lo);
    #elif defined(SHANGRILAB2077_USE_SSE)
        const F4 xe { _mm_shuffle_ps (x.v, x.v, _MM_SHUFFLE (2, 2, 0, 0)) };
        const F4 xo { _mm_shuffle_ps (x.v, x.v, _MM_SHUFFLE (3, 3, 1, 1)) };
        const F4 a = F4::fma (xo, sign1, xe);
        const F4 lo { _mm_shuffle_ps (a.v, a.v, _MM_SHUFFLE (1, 0, 1, 0)) };
        const F4 hi { _mm_shuffle_ps (a.v, a.v, _MM_SHUFFLE (3, 2, 3, 2)) };
        return F4::fma (hi, sign2, lo);
    #else
        alignas(16) float v[4];
        x.store (v);
        const float a0 = v[0] + v[1], a1 = v[0] - v[1];
        const float a2 = v[2] + v[3], a3 = v[2] - v[3];
        return F4::set (a0 + a2, a1 + a3, a0 - a2, a1 - a3);
    #endif
    }

    void resetScalarStates() noexcept
    {
        lpState.fill (0.0f);
        hpState.fill (0.0f);
        dcIn.fill (0.0f);
        dcOut.fill (0.0f);
        writePos = 0;
        smFreeze = 0.0f;
        for (int i = 0; i < NumLines; ++i)
            lfoPhase[static_cast<size_t> (i)] = static_cast<float> (i) * 0.785f;
    }

    static constexpr std::array<float, NumLines> lfoRates {
        0.17f, 0.23f, 0.29f, 0.37f, 0.41f, 0.47f, 0.53f, 0.61f
    };

    double sr = 44100.0;
    size_t writePos = 0, clearCursor = 0;
    float rt60 = 1.6f, damp = 0.30f, hpCoeff = 0.015f, dcCoeff = 0.9968f, modDepthSamples = 8.0f;
    float freezeCoeff = 0.0008f, smFreeze = 0.0f;

    std::vector<float> storage;
    std::array<size_t, NumLines> lineOffset {}, lineSize {}, lineMask {};

    alignas(16) std::array<float, NumLines> baseDelaySamples {};
    alignas(16) std::array<float, NumLines> lineGain {};
    alignas(16) std::array<float, NumLines> lpState {};
    alignas(16) std::array<float, NumLines> hpState {};
    alignas(16) std::array<float, NumLines> dcIn {};
    alignas(16) std::array<float, NumLines> dcOut {};
    alignas(16) std::array<float, NumLines> lfoPhase {};
    alignas(16) std::array<float, NumLines> lfoInc {};
};

//==============================================================================
// Pitch Shifter Estereo de 2 Granos Hann Solapados (Amplitud Constante sin Clicks)
// Usado en:
// - Atril 2 HARMONIZER (DETUNE Discord & FLIP -1 OCT SUB)
// - Atriles 3 & 4 FAR L/R (MicroShift Anti-Comb-Filtering L/R!)
// - Rack Derecho (Octave Shimmer Delay & Dark Shimmer Hall)
//==============================================================================
class DualTapPitchShifter
{
public:
    void prepare (double sampleRate, float windowMs = 46.0f, float initPhaseL = 0.0f, float initPhaseR = 0.50f)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);
        winSamples = std::max (256.0f, windowMs * 0.001f * fs);
        invWin     = 1.0f / winSamples;
        seedPhaseL = initPhaseL;
        seedPhaseR = initPhaseR;

        const size_t needed = static_cast<size_t> (winSamples * 2.15f) + 64;
        bufSize = 1;
        while (bufSize < needed) bufSize <<= 1;
        mask = bufSize - 1;
        storage.assign (bufSize * 2, 0.0f);
        reset();
    }

    void reset()
    {
        std::fill (storage.begin(), storage.end(), 0.0f);
        writePos = 0;
        phaseL = seedPhaseL;
        phaseR = seedPhaseR;
    }

    inline void processStereoSample (float inL, float inR,
                                     float ratioL, float ratioR,
                                     float& outL, float& outR) noexcept
    {
        float* bufL = storage.data();
        float* bufR = bufL + bufSize;
        const size_t wp = writePos;
        const size_t lMask = mask;

        bufL[wp] = inL;
        bufR[wp] = inR;

        outL = readPitchChannel (bufL, wp, lMask, phaseL, ratioL);
        outR = readPitchChannel (bufR, wp, lMask, phaseR, ratioR);

        writePos = (wp + 1) & lMask;
    }

private:
    inline float readPitchChannel (const float* buf, size_t wp, size_t lMask,
                                   float& phase, float pitchRatio) const noexcept
    {
        constexpr float minDelay = 16.0f;
        const float delta = 1.0f - pitchRatio;
        const float absRate = std::abs (delta) * invWin;

        phase += absRate;
        if (phase >= 1.0f) phase -= 1.0f;

        float p2 = phase + 0.5f;
        if (p2 >= 1.0f) p2 -= 1.0f;

        // Ventana Hann exacta: sin^2(pi*p1) + sin^2(pi*p2) == 1.0 siempre
        const float s1 = CyberDspFast::fastSin (phase * juce::MathConstants<float>::pi);
        const float w1 = s1 * s1;
        const float w2 = 1.0f - w1;

        const float d1 = (delta >= 0.0f) ? (minDelay + phase * winSamples)
                                         : (minDelay + (1.0f - phase) * winSamples);
        const float d2 = (delta >= 0.0f) ? (minDelay + p2 * winSamples)
                                         : (minDelay + (1.0f - p2) * winSamples);

        return readFrac (buf, wp, lMask, d1) * w1 + readFrac (buf, wp, lMask, d2) * w2;
    }

    inline float readFrac (const float* buf, size_t wp, size_t lMask, float d) const noexcept
    {
        const float dc = std::clamp (d, 1.0f, static_cast<float> (bufSize - 4));
        const auto dInt = static_cast<size_t> (dc);
        const float frac = dc - static_cast<float> (dInt);
        const size_t idx0 = (wp - dInt) & lMask;
        const size_t idx1 = (idx0 - 1) & lMask;
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    double sr = 44100.0;
    size_t bufSize = 4096, mask = 4095, writePos = 0;
    float winSamples = 1824.0f, invWin = 1.0f / 1824.0f;
    float seedPhaseL = 0.0f, seedPhaseR = 0.50f;
    float phaseL = 0.0f, phaseR = 0.50f;
    std::vector<float> storage;
};

//==============================================================================
// PhaseLockedCyberMicroShift (Single-Tap-Active H3000-style para FAR L/R!)
// - 99% del tiempo lee 1 solo puntero Hermite limpio (0 granulacion, mitad CPU)
// - Empalme sincronizado por fase (~1 vez cada 3-5 s) + ventana Hann constante!
//==============================================================================
class PhaseLockedCyberMicroShift
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);
        const size_t needed = std::max<size_t> (2048, static_cast<size_t> (sr * 0.090) + 64);
        bufSize = 1;
        while (bufSize < needed) bufSize <<= 1;
        mask = bufSize - 1;
        storage.assign (bufSize * 2, 0.0f);
        sweepSamps = 0.018f * fs;
        baseLo     = 0.0040f * fs;
        xfadeInc   = 1.0f / std::max (64.0f, 0.018f * fs);
        reset();
    }

    void reset()
    {
        std::fill (storage.begin(), storage.end(), 0.0f);
        writePos = 0;
        vL.reset();
        vR.reset();
    }

    inline void processStereoSample (float inL, float inR,
                                     float ratioL, float ratioR,
                                     float& outL, float& outR) noexcept
    {
        float* bufL = storage.data();
        float* bufR = bufL + bufSize;
        bufL[writePos] = inL;
        bufR[writePos] = inR;

        const float fs = static_cast<float> (sr);
        outL = stepVoice (vL, bufL, ratioL, fs);
        outR = stepVoice (vR, bufR, ratioR, fs);

        writePos = (writePos + 1) & mask;
    }

private:
    struct Voice
    {
        float dAct = 0.0f, dNxt = 0.0f, xf = 0.0f;
        bool xfading = false, init = false;
        void reset() noexcept { dAct = dNxt = xf = 0.0f; xfading = false; init = false; }
    };

    inline float findLockedDelay (const float* buf, float refD, float targetCenter, float fs) const noexcept
    {
        const float maxD = static_cast<float> (bufSize - 24);
        const int halfS = std::max (8, static_cast<int> (0.0045f * fs));
        float refPat[8];
        const size_t refBase = (writePos - static_cast<size_t> (std::clamp (refD, 4.0f, maxD))) & mask;
        for (int k = 0; k < 8; ++k)
            refPat[k] = buf[(refBase - static_cast<size_t> (k * 2)) & mask];

        float bestD = std::clamp (targetCenter, 4.0f, maxD);
        float bestE = 1.0e30f;
        for (int off = -halfS; off <= halfS; off += 2)
        {
            const float cand = std::clamp (targetCenter + static_cast<float> (off), 4.0f, maxD);
            const size_t cBase = (writePos - static_cast<size_t> (cand)) & mask;
            float err = 0.0f;
            for (int k = 0; k < 8; ++k)
            {
                const float df = buf[(cBase - static_cast<size_t> (k * 2)) & mask] - refPat[k];
                err += df * df;
            }
            if (err < bestE) { bestE = err; bestD = cand; }
        }
        return bestD;
    }

    inline float stepVoice (Voice& v, const float* buf, float ratio, float fs) const noexcept
    {
        const float maxD = static_cast<float> (bufSize - 10);
        const float rate = 1.0f - ratio;
        const float loD  = baseLo;
        const float hiD  = std::min (loD + sweepSamps, maxD - 4.0f);

        if (! v.init)
        {
            v.dAct = (rate < 0.0f) ? hiD : loD;
            v.dNxt = v.dAct;
            v.xfading = false;
            v.xf = 0.0f;
            v.init = true;
        }

        if (! v.xfading)
        {
            const bool need = (rate < 0.0f) ? (v.dAct <= loD) : (v.dAct >= hiD);
            if (need)
            {
                v.dNxt = findLockedDelay (buf, v.dAct, (rate < 0.0f) ? hiD : loD, fs);
                v.xf = 0.0f;
                v.xfading = true;
            }
        }

        v.dAct = std::clamp (v.dAct + rate, 2.0f, maxD);
        if (! v.xfading)
            return readHermite (buf, v.dAct);

        v.dNxt = std::clamp (v.dNxt + rate, 2.0f, maxD);
        v.xf += xfadeInc;
        const float u = std::min (1.0f, v.xf);
        const float wNxt = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * u);
        const float out  = readHermite (buf, v.dAct) * (1.0f - wNxt) + readHermite (buf, v.dNxt) * wNxt;
        if (v.xf >= 1.0f)
        {
            v.dAct = v.dNxt;
            v.xfading = false;
            v.xf = 0.0f;
        }
        return out;
    }

    inline float readHermite (const float* buf, float d) const noexcept
    {
        const float dc = std::clamp (d, 2.0f, static_cast<float> (bufSize - 5));
        const auto di = static_cast<size_t> (dc);
        const float t = dc - static_cast<float> (di);
        const size_t i0  = (writePos - di) & mask;
        const size_t im1 = (i0 + 1) & mask;
        const size_t i1  = (i0 - 1) & mask;
        const size_t i2  = (i1 - 1) & mask;
        const float ym1 = buf[im1], y0 = buf[i0], y1 = buf[i1], y2 = buf[i2];
        const float c1 = 0.5f * (y1 - ym1);
        const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
        return ((c3 * t + c2) * t + c1) * t + y0;
    }

    double sr = 44100.0;
    size_t bufSize = 4096, mask = 4095, writePos = 0;
    float sweepSamps = 864.0f, baseLo = 192.0f, xfadeInc = 0.0012f;
    std::vector<float> storage;
    Voice vL, vR;
};

//==============================================================================
// CyberChorus4Voice (Atril 2 Modo 1: CYBER CHORUS — Juno / Dimension Dark)
// - 4 voces en cuadratura (0/90/180/270 grados) a tasas primas desacopladas
//   de los LFOs de FAR L/R (Capa 3 Anti-Phase: 100% mono-safe!)
// - Huella RAM diminuta (~16 KB @ 48 kHz)
//==============================================================================
class CyberChorus4Voice
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);
        const size_t needed = std::max<size_t> (256, static_cast<size_t> (sr * 0.036) + 16);
        bufSize = 1;
        while (bufSize < needed) bufSize <<= 1;
        mask = bufSize - 1;
        storage.assign (bufSize * 2, 0.0f);

        lfoInc1 = juce::MathConstants<float>::twoPi * 0.43f / fs;
        lfoInc2 = juce::MathConstants<float>::twoPi * 0.67f / fs;
        base1   = 0.0115f * fs;
        base2   = 0.0175f * fs;
        depth1  = 0.0042f * fs;
        depth2  = 0.0052f * fs;
        reset();
    }

    void reset()
    {
        std::fill (storage.begin(), storage.end(), 0.0f);
        writePos = 0;
        ph1 = 0.0f;
        ph2 = 1.5707963f; // 90 deg cuadratura
    }

    inline void processStereoSample (float inL, float inR, float depthScale,
                                     float& outL, float& outR) noexcept
    {
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        constexpr float halfPi = juce::MathConstants<float>::halfPi;

        ph1 += lfoInc1; if (ph1 >= twoPi) ph1 -= twoPi;
        ph2 += lfoInc2; if (ph2 >= twoPi) ph2 -= twoPi;

        float ph1Q = ph1 + halfPi; if (ph1Q >= twoPi) ph1Q -= twoPi;
        float ph2Q = ph2 + halfPi; if (ph2Q >= twoPi) ph2Q -= twoPi;

        float* bL = storage.data();
        float* bR = bL + bufSize;
        const size_t wp = writePos;
        bL[wp] = inL;
        bR[wp] = inR;

        const float dS = std::clamp (depthScale, 0.25f, 1.35f);
        const float m1A = CyberDspFast::fastSin (ph1)  * depth1 * dS;
        const float m1B = CyberDspFast::fastSin (ph1Q) * depth1 * dS;
        const float m2A = CyberDspFast::fastSin (ph2)  * depth2 * dS;
        const float m2B = CyberDspFast::fastSin (ph2Q) * depth2 * dS;

        // Suma cruzada de 4 voces en cuadratura -> gran anchura estereo y suma mono limpia
        const float vL1 = readFrac (bL, wp, base1 + m1A);
        const float vL2 = readFrac (bR, wp, base2 - m2B);
        const float vR1 = readFrac (bR, wp, base1 - m1B);
        const float vR2 = readFrac (bL, wp, base2 + m2A);

        outL = 0.58f * vL1 + 0.42f * vL2;
        outR = 0.58f * vR1 + 0.42f * vR2;

        writePos = (wp + 1) & mask;
    }

private:
    inline float readFrac (const float* buf, size_t wp, float d) const noexcept
    {
        const float dc = std::clamp (d, 1.0f, static_cast<float> (bufSize - 4));
        const auto dInt = static_cast<size_t> (dc);
        const float frac = dc - static_cast<float> (dInt);
        const size_t idx0 = (wp - dInt) & mask;
        const size_t idx1 = (idx0 - 1) & mask;
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    double sr = 44100.0;
    size_t bufSize = 2048, mask = 2047, writePos = 0;
    float lfoInc1 = 0.0001f, lfoInc2 = 0.00015f;
    float base1 = 550.0f, base2 = 840.0f, depth1 = 200.0f, depth2 = 250.0f;
    float ph1 = 0.0f, ph2 = 1.5707963f;
    std::vector<float> storage;
};

//==============================================================================
// Motor Dual de Grano en Reversa Independiente para Atriles 3 & 4 (FLIP REVERSE)
// - Capa 4 Anti-Phase: REV L y REV R operan en fases opuestas (0.0 vs 0.5)
//   y ventanas asimetricas (~7.5% diff) para anchura estereo enorme en mono!
//==============================================================================
class DualReverseStandEngine
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const size_t needed = std::max<size_t> (1024, static_cast<size_t> (sr * 0.68) + 64);
        bufSize = 1;
        while (bufSize < needed) bufSize <<= 1;
        mask = bufSize - 1;
        storage.assign (bufSize * 2, 0.0f);
        clearCursor = storage.size();
        maxSafeWinMs = (static_cast<float> (bufSize - 64) * 0.48f / static_cast<float> (sr)) * 1000.0f;

        toneHp.prepare (sr); toneHp.setHighPass (185.0f, 0.7071f);
        toneLp.prepare (sr); toneLp.setLowPass  (10500.0f, 0.72f);
        reset();
    }

    void reset()
    {
        std::fill (storage.begin(), storage.end(), 0.0f);
        clearCursor = storage.size();
        writePos = 0;
        phase[0] = 0.0f;
        phase[1] = 0.50f; // 50% fase opuesta entre REV L y REV R
        toneHp.reset();
        toneLp.reset();
    }

    void beginProgressiveClear() noexcept
    {
        writePos = 0;
        phase[0] = 0.0f;
        phase[1] = 0.50f;
        toneHp.reset();
        toneLp.reset();
        clearCursor = 0;
    }

    void stepProgressiveClear (size_t maxFloats) noexcept
    {
        if (clearCursor >= storage.size()) return;
        const size_t n = std::min (maxFloats, storage.size() - clearCursor);
        std::memset (storage.data() + clearCursor, 0, n * sizeof (float));
        clearCursor += n;
    }

    void ensureCleared() noexcept
    {
        if (clearCursor < storage.size())
        {
            std::memset (storage.data() + clearCursor, 0, (storage.size() - clearCursor) * sizeof (float));
            clearCursor = storage.size();
        }
    }

    inline void pushStereo (float inL, float inR) noexcept
    {
        float* bL = storage.data();
        float* bR = bL + bufSize;
        bL[writePos] = inL;
        bR[writePos] = inR;
    }

    inline float computeWindowSamples (float winMs) const noexcept
    {
        const float fs = static_cast<float> (sr);
        return std::max (256.0f, std::clamp (winMs, 65.0f, std::min (325.0f, maxSafeWinMs)) * 0.001f * fs);
    }

    inline float readStandReverse (int standIdx01, float W, float invW, bool underworldMode) noexcept
    {
        const size_t c = static_cast<size_t> (standIdx01 & 1);

        float& p1 = phase[c];
        p1 += invW;
        if (p1 >= 1.0f) p1 -= 1.0f;

        float p2 = p1 + 0.5f;
        if (p2 >= 1.0f) p2 -= 1.0f;

        const float s1 = CyberDspFast::fastSin (p1 * juce::MathConstants<float>::pi);
        const float w1 = s1 * s1;
        const float w2 = 1.0f - w1;

        constexpr float minDelay = 16.0f;
        const float d1 = minDelay + 2.0f * p1 * W;
        const float d2 = minDelay + 2.0f * p2 * W;

        const float* buf = storage.data() + (c * bufSize);
        float out = readFrac (buf, d1) * w1 + readFrac (buf, d2) * w2;
        out = toneLp.processSample (standIdx01, toneHp.processSample (standIdx01, out));

        if (underworldMode)
            out = CyberDspFast::fastTanh (out * 1.45f) * 0.78f;

        return out;
    }

    inline void advanceWrite() noexcept { writePos = (writePos + 1) & mask; }

private:
    inline float readFrac (const float* buf, float d) const noexcept
    {
        const float dc = std::clamp (d, 1.0f, static_cast<float> (bufSize - 4));
        const auto dInt = static_cast<size_t> (dc);
        const float frac = dc - static_cast<float> (dInt);
        const size_t idx0 = (writePos - dInt) & mask;
        const size_t idx1 = (idx0 - 1) & mask;
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    double sr = 44100.0;
    float maxSafeWinMs = 325.0f;
    size_t bufSize = 32768, mask = 32767, writePos = 0, clearCursor = 0;
    std::vector<float> storage;
    std::array<float, 2> phase { 0.0f, 0.50f };
    StereoBiquad toneHp, toneLp;
};

//==============================================================================
// Supresor Dinamico de Barro / Aspereza para Sala Cyberpunk
//==============================================================================
class CyberWetCleaner
{
public:
    void prepare (double sampleRate)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);
        mudBp.prepare (sr);   mudBp.setBandPass   (280.0f,  1.20f);
        harshBp.prepare (sr); harshBp.setBandPass (3800.0f, 1.30f);
        sibBp.prepare (sr);   sibBp.setBandPass   (6800.0f, 1.35f);
        atkCoeff    = 1.0f - std::exp (-1.0f / (0.0040f * fs));
        relCoeff    = 1.0f - std::exp (-1.0f / (0.0550f * fs));
        sibAtkCoeff = 1.0f - std::exp (-1.0f / (0.0018f * fs));
        sibRelCoeff = 1.0f - std::exp (-1.0f / (0.0360f * fs));
        reset();
    }

    void reset()
    {
        mudBp.reset(); harshBp.reset(); sibBp.reset();
        refEnv = 0.0f; mudEnv.fill (0.0f); harshEnv.fill (0.0f); sibEnv.fill (0.0f);
    }

    inline void processStereoBlock (float* wetL, float* wetR, const float* dryRefBuf, int numSamples) noexcept
    {
        const float lAtk = atkCoeff, lRel = relCoeff;
        const float lSAtk = sibAtkCoeff, lSRel = sibRelCoeff;
        float lRef = refEnv, lM0 = mudEnv[0], lM1 = mudEnv[1];
        float lH0 = harshEnv[0], lH1 = harshEnv[1];
        float lS0 = sibEnv[0],   lS1 = sibEnv[1];

        for (int i = 0; i < numSamples; ++i)
        {
            const float dryRef = dryRefBuf[i];
            lRef += ((dryRef > lRef) ? lAtk : lRel) * (dryRef - lRef);
            const float gate = std::clamp (lRef * 24.0f, 0.0f, 1.0f);
            const float invN = 1.0f / (lRef + 0.035f);
            const float mTh  = 0.005f + lRef * 0.22f;
            const float hTh  = 0.004f + lRef * 0.17f;
            const float sTh  = 0.003f + lRef * 0.125f;

            float wL = wetL[i];
            const float mL = mudBp.processSample (0, wL);
            lM0 += ((std::abs (mL) > lM0) ? lAtk : lRel) * (std::abs (mL) - lM0);
            wL -= mL * std::clamp (std::max (0.0f, lM0 - mTh) * invN * 1.90f * gate, 0.0f, 0.36f);
            const float hL = harshBp.processSample (0, wL);
            lH0 += ((std::abs (hL) > lH0) ? lAtk : lRel) * (std::abs (hL) - lH0);
            wL -= hL * std::clamp (std::max (0.0f, lH0 - hTh) * invN * 1.80f * gate, 0.0f, 0.30f);
            const float sL = sibBp.processSample (0, wL);
            lS0 += ((std::abs (sL) > lS0) ? lSAtk : lSRel) * (std::abs (sL) - lS0);
            wL -= sL * std::clamp (std::max (0.0f, lS0 - sTh) * invN * 2.20f * gate, 0.0f, 0.42f);
            wetL[i] = wL;

            float wR = wetR[i];
            const float mR = mudBp.processSample (1, wR);
            lM1 += ((std::abs (mR) > lM1) ? lAtk : lRel) * (std::abs (mR) - lM1);
            wR -= mR * std::clamp (std::max (0.0f, lM1 - mTh) * invN * 1.90f * gate, 0.0f, 0.36f);
            const float hR = harshBp.processSample (1, wR);
            lH1 += ((std::abs (hR) > lH1) ? lAtk : lRel) * (std::abs (hR) - lH1);
            wR -= hR * std::clamp (std::max (0.0f, lH1 - hTh) * invN * 1.80f * gate, 0.0f, 0.30f);
            const float sR = sibBp.processSample (1, wR);
            lS1 += ((std::abs (sR) > lS1) ? lSAtk : lSRel) * (std::abs (sR) - lS1);
            wR -= sR * std::clamp (std::max (0.0f, lS1 - sTh) * invN * 2.20f * gate, 0.0f, 0.42f);
            wetR[i] = wR;
        }

        refEnv = lRef;
        mudEnv[0] = lM0; mudEnv[1] = lM1;
        harshEnv[0] = lH0; harshEnv[1] = lH1;
        sibEnv[0] = lS0; sibEnv[1] = lS1;
    }

private:
    StereoBiquad mudBp, harshBp, sibBp;
    float atkCoeff = 0.005f, relCoeff = 0.0004f;
    float sibAtkCoeff = 0.012f, sibRelCoeff = 0.0006f;
    float refEnv = 0.0f;
    std::array<float, 2> mudEnv {}, harshEnv {}, sibEnv {};
};

//==============================================================================
// Rack Derecho: CyberGlitchDelayAndShimmer v1.1 (5 Modos + BPM SYNC + FREEZE)
// 0: Reverse Sync Delay
// 1: Octave Shimmer Delay (NUEVO! Ping-Pong Sync + Octavador Seda + Reverb Difusa)
// 2: Dark Shimmer Hall (FDN SIMD 8 lineas + feedback +1 Oct Shimmer + Freeze)
// 3: Metallic Slap / Tunnel (Eco industrial modulado)
// 4: Custom WAV IR (Convolver estereo)
//==============================================================================
class CyberGlitchDelayAndShimmer
{
public:
    static int getSyncDivisionIndex (float knobValMs) noexcept
    {
        const float norm = std::clamp (knobValMs / 600.0f, 0.0f, 0.9999f);
        return std::clamp (static_cast<int> (std::floor (norm * 8.0f)), 0, 7);
    }

    static const char* getSyncDivisionName (int divIdx) noexcept
    {
        static constexpr std::array<const char*, 8> names {
            "1/16", "1/8T", "1/8", "1/8D", "1/4", "1/4D", "1/2", "1/1"
        };
        return names[static_cast<size_t> (std::clamp (divIdx, 0, 7))];
    }

    static int getModSyncDivisionIndex (float knobValMs) noexcept
    {
        const float norm = std::clamp (knobValMs / 600.0f, 0.0f, 0.9999f);
        return std::clamp (static_cast<int> (std::floor (norm * 8.0f)), 0, 7);
    }

    static const char* getModSyncDivisionName (int divIdx) noexcept
    {
        static constexpr std::array<const char*, 8> names {
            "1/8", "1/4", "1/2", "1 BAR", "2 BAR", "4 BAR", "6 BAR", "8 BAR"
        };
        return names[static_cast<size_t> (std::clamp (divIdx, 0, 7))];
    }

    static float getModRateHzFromKnob (float knobValMs, bool syncToBpm, double hostBpm) noexcept
    {
        if (syncToBpm)
        {
            static constexpr std::array<float, 8> beats {
                0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 24.0f, 32.0f
            };
            const int div = getModSyncDivisionIndex (knobValMs);
            const double bpm = std::clamp (hostBpm, 40.0, 240.0);
            return static_cast<float> ((bpm / 60.0) / static_cast<double> (beats[static_cast<size_t> (div)]));
        }
        const float norm = std::clamp (knobValMs / 600.0f, 0.0f, 1.0f);
        return 0.08f * CyberDspFast::fastExp2 (norm * 5.8138f); // 0.08 Hz .. 4.50 Hz
    }

    void prepare (double sampleRate, int maxBlockSize)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);

        // Buffer de delay 1.35 s = 65536 muestras @ 48 kHz = 512 KB estereo
        const size_t dNeed = std::max<size_t> (4096, static_cast<size_t> (sr * 1.35) + 64);
        delaySize = 1;
        while (delaySize < dNeed) delaySize <<= 1;
        delayMask = delaySize - 1;
        delayStorage.assign (delaySize * 2, 0.0f);
        delayWritePos = 0;
        delayClearCursor = delayStorage.size();

        // Buffer de grano reverso (256 KB @ 48 kHz = 32768 muestras estereo)
        const size_t gNeed = std::max<size_t> (2048, static_cast<size_t> (sr * 0.65) + 64);
        grainSize = 1;
        while (grainSize < gNeed) grainSize <<= 1;
        grainMask = grainSize - 1;
        grainStorage.assign (grainSize * 2, 0.0f);
        grainWritePos = 0;
        grainClearCursor = grainStorage.size();

        // FDN SIMD compacto (~184 KB @ 48 kHz) compartido entre Modes 1, 2 y 3 (0 RAM extra!)
        static constexpr std::array<float, 8> shMaxMs { 39.0f, 49.0f, 60.0f, 73.0f, 86.0f, 101.0f, 118.0f, 136.0f };
        shimmerFdn.prepare (sr, shMaxMs);
        shimmerDiffuser.prepare (sr);
        shimmerPitch.prepare (sr, 52.0f, 0.12f, 0.62f);

        fbHpf.prepare (sr);           fbHpf.setHighPass     (160.0f,  0.7071f);
        fbLpf.prepare (sr);           fbLpf.setLowPass      (4600.0f, 0.72f);
        octPreHpf.prepare (sr);       octPreHpf.setHighPass (200.0f,  0.7071f);
        octPreLpf.prepare (sr);       octPreLpf.setLowPass  (4800.0f, 0.72f);
        octFormantWarm.prepare (sr);  octFormantWarm.setPeak(420.0f,   4.2f, 0.85f);
        octFormantDip1.prepare (sr);  octFormantDip1.setPeak(1750.0f, -6.5f, 1.15f);
        octFormantDip2.prepare (sr);  octFormantDip2.setPeak(3600.0f, -5.5f, 1.25f);
        octSilkHpf.prepare (sr);      octSilkHpf.setHighPass(220.0f,  0.7071f);
        octSilkLpf.prepare (sr);      octSilkLpf.setLowPass (3900.0f, 0.7071f);
        octSilkLpf2.prepare (sr);     octSilkLpf2.setLowPass(3900.0f, 0.7071f);
        shimmerLpf.prepare (sr);      shimmerLpf.setLowPass (7200.0f, 0.72f);
        outHpf.prepare (sr);          outHpf.setHighPass    (75.0f,   0.7071f);
        delaySibBp.prepare (sr);      delaySibBp.setBandPass(6800.0f, 1.35f);
        delaySibAtk = 1.0f - std::exp (-1.0f / (0.0018f * fs));
        delaySibRel = 1.0f - std::exp (-1.0f / (0.0320f * fs));

        // Cyber Phase-Flange (Opcion C): Crossover Low-End Safe (180 Hz) + buffer tape flanger (16 KB @ 48 kHz)
        modLowSplit.prepare (sr, 180.0f);
        const size_t fNeed = std::max<size_t> (512, static_cast<size_t> (sr * 0.016) + 32);
        flangeSize = 1;
        while (flangeSize < fNeed) flangeSize <<= 1;
        flangeMask = flangeSize - 1;
        flangeStorage.assign (flangeSize * 2, 0.0f);
        flangeWritePos = 0;
        modFbLpCoeff = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 4800.0f / fs);
        flangeRefSamps = 0.0032f * fs;
        flangeMaxSpanSamps = 0.0026f * fs;

        smoothCoeff = 1.0f - std::exp (-1.0f / (0.025f * fs));
        duckAtk = 1.0f - std::exp (-1.0f / (0.005f * fs));
        duckRel = 1.0f - std::exp (-1.0f / (0.140f * fs));
        glitchParComp.prepare (sr);

        convolverSpec.sampleRate = sr;
        convolverSpec.maximumBlockSize = static_cast<juce::uint32> (maxBlockSize);
        convolverSpec.numChannels = 2;
        if (customConvolver != nullptr)
            customConvolver->prepare (convolverSpec);

        wasActive = false;
        lastModeIdx = -1;
        lastFdnDecay = -1.0f;
        reset();
    }

    void reset()
    {
        std::fill (delayStorage.begin(), delayStorage.end(), 0.0f);
        std::fill (grainStorage.begin(), grainStorage.end(), 0.0f);
        delayClearCursor = delayStorage.size();
        grainClearCursor = grainStorage.size();
        delayWritePos = grainWritePos = 0;
        shimmerFdn.reset();
        shimmerDiffuser.reset();
        shimmerPitch.reset();
        fbHpf.reset(); fbLpf.reset(); octPreHpf.reset(); octPreLpf.reset();
        octFormantWarm.reset(); octFormantDip1.reset(); octFormantDip2.reset();
        octSilkHpf.reset(); octSilkLpf.reset(); octSilkLpf2.reset(); shimmerLpf.reset(); outHpf.reset();
        delaySibBp.reset(); delaySibEnv.fill (0.0f); delaySibRef = 0.0f;
        modLowSplit.reset();
        std::fill (flangeStorage.begin(), flangeStorage.end(), 0.0f);
        flangeWritePos = 0;
        for (auto& chAp : phApZ) chAp.fill (0.0f);
        phFbState.fill (0.0f);
        flFbState.fill (0.0f);
        modLfoPhase = 0.0f;
        smUnderworld = 0.0f;
        underworldInit = false;
        if (customConvolver != nullptr) customConvolver->reset();
        smDelaySamps = 0.0f;
        delayInit = false;
        grainPhaseL = 0.0f; grainPhaseR = 0.50f;
        shimmerFbL = shimmerFbR = 0.0f;
        duckEnv = 0.0f;
        metalLfo = 0.0f;
        glitchParComp.reset();
    }

    void loadCustomIR (const juce::File& file)
    {
        if (! file.existsAsFile()) return;
        if (customConvolver == nullptr)
        {
            auto conv = std::make_unique<juce::dsp::Convolution>();
            if (convolverSpec.sampleRate > 0.0 && convolverSpec.maximumBlockSize > 0)
                conv->prepare (convolverSpec);
            customConvolver = std::move (conv);
        }
        customConvolver->loadImpulseResponse (file,
                                              juce::dsp::Convolution::Stereo::yes,
                                              juce::dsp::Convolution::Trim::yes,
                                              0);
        customIRLoaded.store (true, std::memory_order_release);
        loadedIRName = file.getFileNameWithoutExtension();
    }

    juce::String getLoadedIRName() const { return loadedIRName; }

    void process (const juce::AudioBuffer<float>& feedBuffer,
                  juce::AudioBuffer<float>& outputBuffer,
                  juce::AudioBuffer<float>& scratchBuffer,
                  bool enabled, int modeIdx, float sendMix,
                  float decayFb, float timeOrPreMs, float stereoWidth,
                  bool syncToBpm, double hostBpm, float extraPreDelayMs,
                  bool freezeOn, bool underworldMode = false,
                  bool parCrushOn = false, float parCrushAmt = 0.0f) noexcept
    {
        if (! enabled || sendMix <= 0.001f || feedBuffer.getNumChannels() < 2 || outputBuffer.getNumChannels() < 2)
        {
            if (wasActive)
            {
                delayWritePos = grainWritePos = 0;
                delayClearCursor = 0;
                grainClearCursor = 0;
                shimmerFdn.beginProgressiveClear();
                shimmerDiffuser.beginProgressiveClear();
                shimmerPitch.reset();
                shimmerFbL = shimmerFbR = 0.0f;
                for (auto& chAp : phApZ) chAp.fill (0.0f);
                phFbState.fill (0.0f); flFbState.fill (0.0f);
                std::fill (flangeStorage.begin(), flangeStorage.end(), 0.0f);
                flangeWritePos = 0;
                duckEnv = 0.0f;
                delayInit = false;
                wasActive = false;
            }
            stepProgressiveClear (2048);
            return;
        }

        if (! wasActive)
        {
            ensureCleared();
            wasActive = true;
        }

        const int numSamples = outputBuffer.getNumSamples();
        if (scratchBuffer.getNumChannels() < 2 || scratchBuffer.getNumSamples() < numSamples)
            scratchBuffer.setSize (2, numSamples, false, false, true);

        const auto* fL = feedBuffer.getReadPointer (0);
        const auto* fR = feedBuffer.getReadPointer (1);
        auto* sL = scratchBuffer.getWritePointer (0);
        auto* sR = scratchBuffer.getWritePointer (1);
        auto* mL = outputBuffer.getWritePointer (0);
        auto* mR = outputBuffer.getWritePointer (1);

        const float fs = static_cast<float> (sr);
        const int mode = std::clamp (modeIdx, 0, 4);

        // Limpia feedback residual al cambiar de modo
        if (mode != lastModeIdx)
        {
            shimmerFbL = 0.0f;
            shimmerFbR = 0.0f;
            if (lastModeIdx >= 0)
            {
                shimmerPitch.reset();
                octSilkHpf.reset();
                octSilkLpf.reset();
                modLowSplit.reset();
                for (auto& chAp : phApZ) chAp.fill (0.0f);
                phFbState.fill (0.0f); flFbState.fill (0.0f);
                std::fill (flangeStorage.begin(), flangeStorage.end(), 0.0f);
                flangeWritePos = 0;
                underworldInit = false;
            }
        }

        // Calcula tiempo de delay (BPM sync o libre)
        float delayMs = std::clamp (timeOrPreMs, 25.0f, 600.0f);
        if (syncToBpm && (mode == 0 || mode == 1 || mode == 3))
        {
            static constexpr std::array<float, 8> beatMults { 0.25f, 0.333333f, 0.50f, 0.75f, 1.0f, 1.5f, 2.0f, 4.0f };
            const int div = getSyncDivisionIndex (timeOrPreMs);
            const double bpm = std::clamp (hostBpm, 40.0, 240.0);
            delayMs = static_cast<float> ((60000.0 / bpm) * beatMults[static_cast<size_t> (div)]);
            if (mode == 3) delayMs *= 0.25f;
        }
        else if (mode == 3)
        {
            delayMs = juce::jmap (std::clamp (timeOrPreMs, 0.0f, 600.0f), 0.0f, 600.0f, 14.0f, 145.0f);
        }

        const float maxDelayMs = (static_cast<float> (delaySize - 64) / fs) * 1000.0f;
        const float targetDelaySamps = std::clamp (delayMs, 8.0f, maxDelayMs) * 0.001f * fs;

        if (! delayInit)
        {
            smDelaySamps = targetDelaySamps;
            delayInit = true;
        }

        if (mode == 0) // 0: REVERSE SYNC DELAY (Ping-pong reverso limpio sincronizado)
        {
            lastModeIdx = 0;
            const float fbGain    = freezeOn ? 0.992f : std::clamp (decayFb * 0.82f, 0.05f, 0.84f);
            const float maxGrainW = (static_cast<float> (grainSize - 64) / 2.2f);
            const float winSamps  = std::clamp (smDelaySamps * 0.62f, 0.055f * fs, maxGrainW);
            const float invWinS   = 1.0f / std::max (64.0f, winSamps);

            float* dL = delayStorage.data();
            float* dR = dL + delaySize;
            float* gL = grainStorage.data();
            float* gR = gL + grainSize;

            for (int i = 0; i < numSamples; ++i)
            {
                smDelaySamps += smoothCoeff * (targetDelaySamps - smDelaySamps);

                float inL = freezeOn ? 0.0f : fL[i];
                float inR = freezeOn ? 0.0f : fR[i];

                // De-esser paralelo suave (6.8 kHz) para que las "S" vocales no salpiquen en reversa
                const float rawAbs = 0.5f * (std::abs (inL) + std::abs (inR));
                delaySibRef += ((rawAbs > delaySibRef) ? delaySibAtk : delaySibRel) * (rawAbs - delaySibRef);
                const float sTh = 0.003f + delaySibRef * 0.14f;
                const float invS = 1.0f / (delaySibRef + 0.025f);
                const float sbL = delaySibBp.processSample (0, inL);
                delaySibEnv[0] += ((std::abs (sbL) > delaySibEnv[0]) ? delaySibAtk : delaySibRel) * (std::abs (sbL) - delaySibEnv[0]);
                inL -= sbL * std::clamp (std::max (0.0f, delaySibEnv[0] - sTh) * invS * 2.10f, 0.0f, 0.48f);
                const float sbR = delaySibBp.processSample (1, inR);
                delaySibEnv[1] += ((std::abs (sbR) > delaySibEnv[1]) ? delaySibAtk : delaySibRel) * (std::abs (sbR) - delaySibEnv[1]);
                inR -= sbR * std::clamp (std::max (0.0f, delaySibEnv[1] - sTh) * invS * 2.10f, 0.0f, 0.48f);

                const float tapL = readRingFrac (dL, delayWritePos, delayMask, delaySize, smDelaySamps);
                const float tapR = readRingFrac (dR, delayWritePos, delayMask, delaySize, smDelaySamps * 0.985f);

                gL[grainWritePos] = inL + tapR * fbGain;
                gR[grainWritePos] = inR + tapL * fbGain;

                grainPhaseL += invWinS; if (grainPhaseL >= 1.0f) grainPhaseL -= 1.0f;
                grainPhaseR += invWinS; if (grainPhaseR >= 1.0f) grainPhaseR -= 1.0f;

                auto readRevGrain = [&] (const float* gBuf, float p1) noexcept -> float
                {
                    float p2 = p1 + 0.5f;
                    if (p2 >= 1.0f) p2 -= 1.0f;
                    const float s1 = CyberDspFast::fastSin (p1 * juce::MathConstants<float>::pi);
                    const float w1 = s1 * s1;
                    const float w2 = 1.0f - w1;
                    const float gd1 = 16.0f + 2.0f * p1 * winSamps;
                    const float gd2 = 16.0f + 2.0f * p2 * winSamps;
                    return readRingFrac (gBuf, grainWritePos, grainMask, grainSize, gd1) * w1
                         + readRingFrac (gBuf, grainWritePos, grainMask, grainSize, gd2) * w2;
                };

                float revL = readRevGrain (gL, grainPhaseL);
                float revR = readRevGrain (gR, grainPhaseR);

                revL = fbLpf.processSample (0, fbHpf.processSample (0, revL));
                revR = fbLpf.processSample (1, fbHpf.processSample (1, revR));

                dL[delayWritePos] = CyberDspFast::fastTanh (revL * 0.92f);
                dR[delayWritePos] = CyberDspFast::fastTanh (revR * 0.92f);

                sL[i] = revL;
                sR[i] = revR;

                delayWritePos = (delayWritePos + 1) & delayMask;
                grainWritePos = (grainWritePos + 1) & grainMask;
            }
        }
        else if (mode == 1) // 1: CYBER PHASE-FLANGE (Opcion C: Optical Bi-Phase en Alley / Thru-Zero Tape Flanger en Underworld)
        {
            lastModeIdx = 1;

            const float rateHz = getModRateHzFromKnob (timeOrPreMs, syncToBpm, hostBpm);
            constexpr float pi     = juce::MathConstants<float>::pi;
            constexpr float twoPi  = juce::MathConstants<float>::twoPi;
            constexpr float halfPi = juce::MathConstants<float>::halfPi;

            // Cuando FREEZE esta activo, el LFO se detiene suavemente creando un filtro/comb congelado!
            const float lfoInc = freezeOn ? 0.0f : (twoPi * rateHz / fs);
            const float stereoPhaseOff = std::clamp (stereoWidth, 0.0f, 1.5f) * halfPi; // 0..135 deg (90 deg @ 1.0)
            const float phFb = std::clamp (decayFb * 0.78f, 0.0f, 0.78f);
            const float flFb = std::clamp (decayFb * 0.72f, 0.0f, 0.72f);
            const float targetUw = underworldMode ? 1.0f : 0.0f;
            if (! underworldInit)
            {
                smUnderworld = targetUw;
                underworldInit = true;
            }

            const float invFsPi = pi / fs;
            const float lFbLp   = modFbLpCoeff;
            const float refD    = flangeRefSamps;
            const float spanD   = flangeMaxSpanSamps;
            float* flBufL = flangeStorage.data();
            float* flBufR = flBufL + flangeSize;
            size_t fWp = flangeWritePos;
            const size_t fMask = flangeMask;
            const size_t fSize = flangeSize;

            for (int i = 0; i < numSamples; ++i)
            {
                smUnderworld += smoothCoeff * (targetUw - smUnderworld);
                if (std::abs (targetUw - smUnderworld) < 1.0e-4f) smUnderworld = targetUw;

                modLfoPhase += lfoInc;
                if (modLfoPhase >= twoPi) modLfoPhase -= twoPi;

                float phR = modLfoPhase + stereoPhaseOff;
                if (phR >= twoPi) phR -= twoPi;

                // Low-End Safe (< 180 Hz): solo modulamos > 180 Hz para mantener bombo, bajo y cuerpo vocal intactos
                float loL = 0.0f, hiL = 0.0f;
                float loR = 0.0f, hiR = 0.0f;
                modLowSplit.processSample (0, fL[i], loL, hiL);
                modLowSplit.processSample (1, fR[i], loR, hiR);

                const float sinL = CyberDspFast::fastSin (modLfoPhase);
                const float sinR = CyberDspFast::fastSin (phR);

                float outPhL = 0.0f, outPhR = 0.0f;
                float outFlL = 0.0f, outFlR = 0.0f;

                // Rama A: OPTICAL BI-PHASE (6 etapas All-Pass, barrido logaritmico 240..3840 Hz, feedback calido)
                if (smUnderworld < 0.999f)
                {
                    const float fcL = 240.0f * CyberDspFast::fastExp2 ((0.5f + 0.5f * sinL) * 4.0f);
                    const float fcR = 240.0f * CyberDspFast::fastExp2 ((0.5f + 0.5f * sinR) * 4.0f);
                    const float gL  = CyberDspFast::fastTan (fcL * invFsPi);
                    const float gR  = CyberDspFast::fastTan (fcR * invFsPi);
                    const float cL  = (gL - 1.0f) / (gL + 1.0f);
                    const float cR  = (gR - 1.0f) / (gR + 1.0f);

                    float xL = hiL + phFbState[0] * phFb;
                    auto& zL = phApZ[0];
                    for (size_t st = 0; st < 6; ++st)
                    {
                        const float ap = cL * xL + zL[st];
                        zL[st] = xL - cL * ap;
                        xL = ap;
                    }
                    phFbState[0] += lFbLp * (CyberDspFast::fastTanh (xL * 0.95f) - phFbState[0]);
                    outPhL = xL * 0.76f + hiL * 0.28f;

                    float xR = hiR + phFbState[1] * phFb;
                    auto& zR = phApZ[1];
                    for (size_t st = 0; st < 6; ++st)
                    {
                        const float ap = cR * xR + zR[st];
                        zR[st] = xR - cR * ap;
                        xR = ap;
                    }
                    phFbState[1] += lFbLp * (CyberDspFast::fastTanh (xR * 0.95f) - phFbState[1]);
                    outPhR = xR * 0.76f + hiR * 0.28f;
                }

                // Rama B: THRU-ZERO TAPE FLANGER (2 cintas cruzando el punto cero 3.2 ms + saturacion VHS en feedback)
                if (smUnderworld > 0.001f)
                {
                    flBufL[fWp] = hiL + flFbState[0] * flFb;
                    flBufR[fWp] = hiR + flFbState[1] * flFb;

                    // Curva suave que acaricia el cruce por cero (0.6..5.8 ms pasando exactamente por 3.2 ms)
                    const float shL = 0.55f * sinL + 0.45f * (sinL * sinL * sinL);
                    const float shR = 0.55f * sinR + 0.45f * (sinR * sinR * sinR);

                    const float refL = readRingFrac (flBufL, fWp, fMask, fSize, refD);
                    const float swpL = readRingFrac (flBufL, fWp, fMask, fSize, refD + shL * spanD);
                    flFbState[0] += lFbLp * (CyberDspFast::fastTanh (swpL * 0.95f) - flFbState[0]);
                    outFlL = (refL - 0.90f * swpL) * 0.80f;

                    const float refR = readRingFrac (flBufR, fWp, fMask, fSize, refD);
                    const float swpR = readRingFrac (flBufR, fWp, fMask, fSize, refD + shR * spanD);
                    flFbState[1] += lFbLp * (CyberDspFast::fastTanh (swpR * 0.95f) - flFbState[1]);
                    outFlR = (refR - 0.90f * swpR) * 0.80f;

                    fWp = (fWp + 1) & fMask;
                }

                const float invUw = 1.0f - smUnderworld;
                sL[i] = outPhL * invUw + outFlL * smUnderworld;
                sR[i] = outPhR * invUw + outFlR * smUnderworld;
            }
            flangeWritePos = fWp;
        }
        else if (mode == 2 || mode == 3) // 2: DARK SHIMMER HALL | 3: METALLIC SLAP / TUNNEL
        {
            const bool isShimmer = (mode == 2);
            if (mode != lastModeIdx || std::abs (decayFb - lastFdnDecay) > 0.004f)
            {
                static constexpr std::array<float, 8> shimDelays  { 33.1f, 41.9f, 52.3f, 64.1f, 76.9f, 91.1f, 106.3f, 123.7f };
                static constexpr std::array<float, 8> metalDelays { 13.7f, 17.9f, 22.7f, 28.3f, 34.9f, 41.3f, 48.7f,  57.1f  };

                const float rt60 = isShimmer ? (1.6f + decayFb * 6.4f) : (0.55f + decayFb * 2.2f);
                const float damp = isShimmer ? 0.34f : 0.14f;
                const float mod  = isShimmer ? 0.65f : 1.15f;
                const float lCut = isShimmer ? 115.0f : 220.0f;

                shimmerFdn.setProfile (isShimmer ? shimDelays : metalDelays, rt60, damp, mod, lCut);
                lastModeIdx  = mode;
                lastFdnDecay = decayFb;
            }

            const float preMs = isShimmer ? (std::clamp (timeOrPreMs, 0.0f, 180.0f) + extraPreDelayMs) : delayMs;
            const float preSampsTarget = std::clamp (preMs * 0.001f * fs, 1.0f, static_cast<float> (delaySize - 16));
            const float lfoInc = juce::MathConstants<float>::twoPi * 1.45f / fs;
            constexpr float twoPi = juce::MathConstants<float>::twoPi;

            float* dL = delayStorage.data();
            float* dR = dL + delaySize;

            for (int i = 0; i < numSamples; ++i)
            {
                smDelaySamps += smoothCoeff * (preSampsTarget - smDelaySamps);

                dL[delayWritePos] = fL[i];
                dR[delayWritePos] = fR[i];

                float modOffset = 0.0f;
                if (! isShimmer)
                {
                    metalLfo += lfoInc;
                    if (metalLfo >= twoPi) metalLfo -= twoPi;
                    modOffset = CyberDspFast::fastSin (metalLfo) * (0.00085f * fs);
                }

                float inL = readRingFrac (dL, delayWritePos, delayMask, delaySize, smDelaySamps + modOffset);
                float inR = readRingFrac (dR, delayWritePos, delayMask, delaySize, smDelaySamps - modOffset);

                if (isShimmer)
                {
                    const float shimAmt = std::clamp (0.18f + decayFb * 0.24f, 0.0f, 0.42f) * (freezeOn ? 0.0f : 1.0f);
                    inL += shimmerFbL * shimAmt;
                    inR += shimmerFbR * shimAmt;
                }

                shimmerDiffuser.processStereo (inL, inR, isShimmer ? 0.62f : 0.44f);

                float outL = 0.0f, outR = 0.0f;
                shimmerFdn.processStereo (inL, inR, outL, outR, freezeOn);

                if (isShimmer)
                {
                    float pL = 0.0f, pR = 0.0f;
                    shimmerPitch.processStereoSample (outL, outR, 2.0f, 1.994f, pL, pR);
                    shimmerFbL = shimmerLpf.processSample (0, pL);
                    shimmerFbR = shimmerLpf.processSample (1, pR);
                    sL[i] = outL + shimmerFbL * 0.22f;
                    sR[i] = outR + shimmerFbR * 0.22f;
                }
                else
                {
                    sL[i] = outL * 0.78f + inL * 0.34f;
                    sR[i] = outR * 0.78f + inR * 0.34f;
                }

                delayWritePos = (delayWritePos + 1) & delayMask;
            }
        }
        else // 4: CUSTOM WAV IR
        {
            lastModeIdx = 4;
            if (customIRLoaded.load (std::memory_order_acquire) && customConvolver != nullptr)
            {
                std::memcpy (sL, fL, static_cast<size_t> (numSamples) * sizeof (float));
                std::memcpy (sR, fR, static_cast<size_t> (numSamples) * sizeof (float));
                juce::dsp::AudioBlock<float> block (scratchBuffer.getArrayOfWritePointers(), 2, static_cast<size_t> (numSamples));
                juce::dsp::ProcessContextReplacing<float> ctx (block);
                customConvolver->process (ctx);
            }
            else
            {
                std::memset (sL, 0, static_cast<size_t> (numSamples) * sizeof (float));
                std::memset (sR, 0, static_cast<size_t> (numSamples) * sizeof (float));
            }
        }

        // HPF limpio + Parallel Crush (si PAR ROUTE == Glitch / Ch) + Auto-Ducking + Ancho estereo
        outHpf.processStereoBlock (sL, sR, numSamples);
        if (parCrushOn && parCrushAmt > 0.001f)
            glitchParComp.processParallelCrushBlock (sL, sR, numSamples, parCrushAmt);

        const float midGain  = 0.5f * sendMix;
        const float effWidth = (mode == 1) ? std::clamp (0.45f + stereoWidth * 0.55f, 0.45f, 1.25f) : stereoWidth;
        const float sideGain = 0.5f * effWidth * sendMix;
        const float lDAtk = duckAtk, lDRel = duckRel;
        float lDuck = duckEnv;

        for (int i = 0; i < numSamples; ++i)
        {
            const float dryDet = std::max (std::abs (fL[i]), std::abs (fR[i]));
            lDuck += ((dryDet > lDuck) ? lDAtk : lDRel) * (dryDet - lDuck);
            const float duckGain = freezeOn ? 1.0f : (1.0f / (1.0f + lDuck * 1.65f));

            const float cL = sL[i] * duckGain;
            const float cR = sR[i] * duckGain;
            const float mid  = (cL + cR) * midGain;
            const float side = (cL - cR) * sideGain;
            mL[i] += mid + side;
            mR[i] += mid - side;
        }
        duckEnv = lDuck;
    }

private:
    void stepProgressiveClear (size_t budget) noexcept
    {
        if (delayClearCursor < delayStorage.size())
        {
            const size_t n = std::min (budget, delayStorage.size() - delayClearCursor);
            std::memset (delayStorage.data() + delayClearCursor, 0, n * sizeof (float));
            delayClearCursor += n;
            return;
        }
        if (grainClearCursor < grainStorage.size())
        {
            const size_t n = std::min (budget, grainStorage.size() - grainClearCursor);
            std::memset (grainStorage.data() + grainClearCursor, 0, n * sizeof (float));
            grainClearCursor += n;
            return;
        }
        shimmerDiffuser.stepProgressiveClear (budget);
        shimmerFdn.stepProgressiveClear (budget);
    }

    void ensureCleared() noexcept
    {
        if (delayClearCursor < delayStorage.size())
        {
            std::memset (delayStorage.data() + delayClearCursor, 0, (delayStorage.size() - delayClearCursor) * sizeof (float));
            delayClearCursor = delayStorage.size();
        }
        if (grainClearCursor < grainStorage.size())
        {
            std::memset (grainStorage.data() + grainClearCursor, 0, (grainStorage.size() - grainClearCursor) * sizeof (float));
            grainClearCursor = grainStorage.size();
        }
        shimmerDiffuser.ensureCleared();
        shimmerFdn.ensureCleared();
    }

    static inline float readRingFrac (const float* buf, size_t wp, size_t lMask, size_t lSize, float d) noexcept
    {
        const float dc = std::clamp (d, 1.0f, static_cast<float> (lSize - 4));
        const auto dInt = static_cast<size_t> (dc);
        const float frac = dc - static_cast<float> (dInt);
        const size_t idx0 = (wp - dInt) & lMask;
        const size_t idx1 = (idx0 - 1) & lMask;
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    double sr = 44100.0;
    size_t delaySize = 65536, delayMask = 65535, delayWritePos = 0, delayClearCursor = 0;
    std::vector<float> delayStorage;

    size_t grainSize = 32768, grainMask = 32767, grainWritePos = 0, grainClearCursor = 0;
    std::vector<float> grainStorage;

    CyberHadamardFDN shimmerFdn;
    CyberStereoDiffuserN<2> shimmerDiffuser;
    DualTapPitchShifter shimmerPitch;
    StereoBiquad fbHpf, fbLpf, octPreHpf, octPreLpf;
    StereoBiquad octFormantWarm, octFormantDip1, octFormantDip2;
    StereoBiquad octSilkHpf, octSilkLpf, octSilkLpf2, shimmerLpf, outHpf, delaySibBp;
    float delaySibAtk = 0.012f, delaySibRel = 0.0007f, delaySibRef = 0.0f;
    std::array<float, 2> delaySibEnv { 0.0f, 0.0f };

    float smoothCoeff = 0.001f, smDelaySamps = 0.0f;
    float duckAtk = 0.005f, duckRel = 0.0002f, duckEnv = 0.0f;
    float grainPhaseL = 0.0f, grainPhaseR = 0.50f;
    float shimmerFbL = 0.0f, shimmerFbR = 0.0f;
    float metalLfo = 0.0f;
    bool delayInit = false, wasActive = false;

    // Estado de Cyber Phase-Flange (Optical Bi-Phase + Thru-Zero Tape Flanger)
    LR2SplitStereo modLowSplit;
    size_t flangeSize = 2048, flangeMask = 2047, flangeWritePos = 0;
    std::vector<float> flangeStorage;
    std::array<std::array<float, 6>, 2> phApZ {};
    std::array<float, 2> phFbState { 0.0f, 0.0f }, flFbState { 0.0f, 0.0f };
    float modFbLpCoeff = 0.35f, flangeRefSamps = 154.0f, flangeMaxSpanSamps = 125.0f;
    float modLfoPhase = 0.0f, smUnderworld = 0.0f;
    bool underworldInit = false;
    int lastModeIdx = -1;
    float lastFdnDecay = -1.0f;

    CyberDynamicsStage glitchParComp;
    juce::dsp::ProcessSpec convolverSpec { 44100.0, 512u, 2u };
    std::unique_ptr<juce::dsp::Convolution> customConvolver;
    std::atomic<bool> customIRLoaded { false };
    juce::String loadedIRName { "No IR Loaded" };
};

//==============================================================================
// Configuracion del Stage 3D de Shangri-Lab 2077 v1.1
//==============================================================================
struct CyberRoomConfig
{
    int modeIdx = 1;       // 0: Reverb (100% Wet), 1: Cyber Stage
    int sourceIdx = 0;     // 0..6 clasicos, 7: Line/Direct, 8-9: FRFR Mono/Stereo, 10: Subway PA, 11: Arcade, 12: Walkie, 13: Boombox
    int roomIdx = 0;       // 0: SURFACE (Neon Alley), 1: HYPER (Underworld Subway)
    bool freezeOn = false;
    bool phaseSafe = true;
    bool phaseInvert = false;
    bool mainStereo = false;
    bool deMudOn = false;

    // Stand 2 (v1.1): 0: DETUNE (Discord), 1: CYBER CHORUS, 2: CYBER SLAP | FLIP: -1 OCT SUB
    int  mic2HarmMode = 0;
    bool mic2Flipped  = false;
    bool farFlipped   = false; // FLIP ON -> REVERSE L/R

    std::uint8_t soloMask = 0;
    float pairSpread = 1.0f;
    float roomAttack = 0.0f;
    float roomAirTail = 0.48f;

    bool roomParallelCrush = false;
    bool mainParallelCrush = false;
    float roomParallelAmt  = 0.35f;

    double hostBpm = 120.0;
    bool delaySync = true;

    std::array<float, 4> micX    { 0.0f, 0.0f, -0.56f, 0.56f };
    std::array<float, 4> micY    { 0.16f, 0.45f, 0.68f, 0.68f };
    std::array<float, 4> micGain { 1.0f, 0.26f, 0.28f, 0.28f };
};

//==============================================================================
// Motor Acustico Completo de Shangri-Lab 2077 v1.1 (SIMD + Blindaje Anti-Phase 4 Capas)
// - Capa 1: Low-End Phase Shield (HPF 145/120 Hz en FAR & Stand 2 normal; CORE domina graves)
// - Capa 2: Anti-Comb-Filtering & MicroShift real en FAR L/R (micro-pitch opuesto + all-pass 3 etapas)
// - Capa 3: Separacion de fase Stand 2 vs CORE/FAR + Sub-Octava (-1 OCT) 100% mono < 120 Hz
// - Capa 4: Asimetria de ventana (7.5%) + fase opuesta (50%) en FLIP REVERSE L/R
//==============================================================================
class CyberAcousticEngine
{
public:
    static float computeStandDistanceMeters (int roomIdx, float micX, float micY) noexcept
    {
        const bool underworld = (roomIdx != 0);
        const float roomW = underworld ? 11.5f : 9.5f;
        const float roomD = underworld ? 42.0f : 30.0f;
        const float xClamped = std::clamp (micX, -1.0f, 1.0f);
        const float yClamped = std::clamp (micY, 0.0f, 1.0f);
        const float depthFactor = juce::jmap (yClamped, 0.0f, 1.0f, 0.55f, 1.0f);
        const float mx = xClamped * (roomW * 0.44f) * depthFactor;
        const float my = juce::jmap (yClamped, 0.0f, 1.0f, 0.45f, roomD * 0.65f);
        return std::hypot (mx, my);
    }

    static float computeMainDirectDelayMs (int roomIdx, float mic1X, float mic1Y) noexcept
    {
        return (computeStandDistanceMeters (roomIdx, mic1X, mic1Y) / 343.0f) * 1000.0f;
    }

    void prepare (double sampleRate, int maxBlockSize)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);
        srScale44k = 44100.0f / fs;
        smoothCoeff = 1.0f - std::exp (-1.0f / (0.028f * fs));
        erDampAlleyCoeff   = std::pow (0.14f, srScale44k);
        erDampSubwayCoeff  = std::pow (0.28f, srScale44k);
        mainAirCoeffCached = std::pow (0.34f, srScale44k);
        farAirAlleyCoeff   = std::pow (0.42f, srScale44k);
        farAirSubwayCoeff  = std::pow (0.58f, srScale44k);
        subMonoLpCoeff     = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 120.0f / fs);
        smoothInitialized  = false;
        smSumNorm = 1.0f;
        wasRoomActive = false;
        wasRevActive  = false;

        transFastCoeff = 1.0f - std::exp (-1.0f / (0.0018f * fs));
        transSlowCoeff = 1.0f - std::exp (-1.0f / (0.0280f * fs));
        atkFastCoeff   = 1.0f - std::exp (-1.0f / (0.0015f * fs));
        atkFastRelCoeff= 1.0f - std::exp (-1.0f / (0.0180f * fs));
        atkSlowCoeff   = 1.0f - std::exp (-1.0f / (0.0350f * fs));
        atkSlowRelCoeff= 1.0f - std::exp (-1.0f / (0.1200f * fs));
        atkDipSmCoeff  = 1.0f - std::exp (-1.0f / (0.0035f * fs));

        // Buffer ER calibrado hasta Underworld Subway 42m (pared fondo max ~244 ms -> 265 ms = 128 KB @ 48 kHz)
        const size_t erNeed = std::max<size_t> (128, static_cast<size_t> (sr * 0.265) + 16);
        erBufSize = 1;
        while (erBufSize < erNeed) erBufSize <<= 1;
        erMask = erBufSize - 1;
        erStorage.assign (erBufSize * 2, 0.0f);
        erWritePos = 0;
        erClearCursor = erStorage.size();

        // FDN SIMD de Sala (~192 KB @ 48 kHz)
        static constexpr std::array<float, 8> roomMaxMs { 43.0f, 54.0f, 66.0f, 78.0f, 92.0f, 108.0f, 124.0f, 142.0f };
        roomDiffuser.prepare (sr);
        roomFdn.prepare (sr, roomMaxMs);

        // Stand 2: Detune/Sub Shifter (fases desacopladas 0.19/0.69) + Cyber Chorus 4-voces + filtros Slap
        harmShifter.prepare (sr, 44.0f, 0.19f, 0.69f);
        cyberChorus.prepare (sr);
        harmSubLpf.prepare  (sr); harmSubLpf.setLowPass  (3400.0f, 0.72f);
        harmHiHpf.prepare   (sr); harmHiHpf.setHighPass  (155.0f,  0.7071f);
        slapLpf.prepare     (sr); slapLpf.setLowPass     (4800.0f, 0.72f);

        // Stands 3 & 4: MicroShift Anti-Comb-Filtering (~32 KB) + Reverse Engine
        farMicroShift.prepare (sr);
        farReverse.prepare (sr);

        // Rack derecho Glitch & Shimmer
        glitchRack.prepare (sr, maxBlockSize);

        roomAmbComp.prepare (sr);
        mainCoreComp.prepare (sr);
        roomWetCleaner.prepare (sr);
        mic2Eq.prepare (sr);
        mic3Eq.prepare (sr);
        mic4Eq.prepare (sr);

        // Capa 2: 3 etapas All-Pass complementarias L vs R para decorrelacion Anti-Comb-Filtering
        farLDecor1.prepare (sr,  310.0f); farLDecor2.prepare (sr,  890.0f); farLDecor3.prepare (sr, 2350.0f);
        farRDecor1.prepare (sr,  460.0f); farRDecor2.prepare (sr, 1270.0f); farRDecor3.prepare (sr, 3420.0f);

        mainProxShelf.prepare (sr);
        farPhaseHpf.prepare (sr); farPhaseHpf.setHighPass (145.0f, 0.7071f);
        farDirHpf.prepare   (sr); farDirHpf.setHighPass   (145.0f, 0.7071f);
        roomLowShelf.prepare (sr);
        roomMidPeak.prepare (sr);
        roomHighShelf.prepare (sr);
        roomAirTailShelf.prepare (sr);
        roomBoomDip.prepare (sr); roomBoomDip.setPeak (235.0f, -2.2f, 1.05f);
        roomSubHpf.prepare (sr);  roomSubHpf.setHighPass (46.0f, 0.7071f);
        deMudHpf.prepare (sr);    deMudHpf.setHighPass (175.0f, 0.7071f);
        deMudDip.prepare (sr);    deMudDip.setPeak (285.0f, -3.4f, 1.10f);

        lastProxDb = -99.0f;
        lastAirTail = -1.0f;
        lastRoomProfileIdx = -1;
        lastRoomProfileAir = -1.0f;
        lastHarmSubRoom = -1;
        mainAirLpL = mainAirLpR = 0.0f;
        farAirLpL = farAirLpR = 0.0f;
        standErLpL.fill (0.0f); standErLpR.fill (0.0f);
        subMonoLpL = subMonoLpR = 0.0f;
        ambTransFastL = ambTransFastR = 0.0f;
        ambTransSlowL = ambTransSlowR = 0.0f;
        atkFastEnv = atkSlowEnv = 0.0f;
        atkFadePos = atkSmGain = 1.0f;
        atkArmed = true;
        lfoPhaseL = 0.0f; lfoPhaseR = 1.5707963f;
    }

    void reset()
    {
        std::fill (erStorage.begin(), erStorage.end(), 0.0f);
        erClearCursor = erStorage.size();
        resetRoomScalarStates();
        roomDiffuser.reset();
        roomFdn.reset();
        harmShifter.reset();
        cyberChorus.reset();
        farMicroShift.reset();
        farReverse.reset();
        glitchRack.reset();
        wasRoomActive = false;
        wasRevActive  = false;
        lastAirTail = -1.0f;
        lastRoomProfileIdx = -1;
    }

    void notifyRoomBypassed()
    {
        if (wasRoomActive)
        {
            resetRoomScalarStates();
            erClearCursor = 0;
            roomDiffuser.beginProgressiveClear();
            roomFdn.beginProgressiveClear();
            farReverse.beginProgressiveClear();
            harmShifter.reset();
            cyberChorus.reset();
            farMicroShift.reset();
            wasRoomActive = false;
            wasRevActive  = false;
        }
        stepRoomProgressiveClear (2048);
    }

    void loadCustomIR (const juce::File& file) { glitchRack.loadCustomIR (file); }
    juce::String getLoadedIRName() const       { return glitchRack.getLoadedIRName(); }

    void updateMicEq (int micIndex012, bool eqOn, int eqMode, float hpfHz, float lpfHz,
                      const std::array<float, 6>& bandDb)
    {
        if (micIndex012 == 0)      mic2Eq.configure (eqOn, eqMode, hpfHz, lpfHz, bandDb);
        else if (micIndex012 == 1) mic3Eq.configure (eqOn, eqMode, hpfHz, lpfHz, bandDb);
        else if (micIndex012 == 2) mic4Eq.configure (eqOn, eqMode, hpfHz, lpfHz, bandDb);
    }

    void processCyberRoom (juce::AudioBuffer<float>& buffer,
                           const CyberRoomConfig& cfg,
                           juce::AudioBuffer<float>* mainTapOut = nullptr) noexcept
    {
        if (buffer.getNumChannels() < 2) return;

        if (! wasRoomActive)
        {
            ensureRoomCleared();
            wasRoomActive = true;
        }

        const bool underworld = (cfg.roomIdx != 0);
        const float airTail   = std::clamp (cfg.roomAirTail, 0.0f, 1.0f);

        if (std::abs (airTail - lastAirTail) > 0.005f)
        {
            // Esquina en 8.5 kHz (sobre sibilancia 6-7 kHz) para brillo cyber vidrioso sin aspereza
            roomAirTailShelf.setHighShelf (8500.0f, juce::jmap (airTail, 0.0f, 1.0f, -1.6f, 3.2f));
            lastAirTail = airTail;
        }

        static constexpr std::array<float, 8> alleyDelays   { 23.3f, 31.1f, 39.7f, 48.3f, 58.9f, 69.7f, 82.1f, 96.7f  };
        static constexpr std::array<float, 8> subwayDelays  { 37.9f, 47.3f, 59.1f, 71.7f, 84.9f, 99.7f, 115.3f, 134.1f };

        const float targetLowDb  = underworld ?  2.8f : -0.6f;
        const float targetMidDb  = underworld ?  0.8f :  0.5f;
        const float targetHighDb = underworld ? -1.4f :  2.2f;
        const float lowFreq  = underworld ? 105.0f  : 140.0f;
        const float midFreq  = underworld ? 820.0f  : 2350.0f;
        const float highFreq = underworld ? 7800.0f : 9200.0f;

        const float baseRt60 = underworld ? 4.20f : 1.35f;
        const float damp44   = underworld ? 0.34f : 0.22f;
        const float lfCutHz  = underworld ? 65.0f : 145.0f;
        const float erDampCoeff = underworld ? erDampSubwayCoeff : erDampAlleyCoeff;

        const bool roomChanged = (cfg.roomIdx != lastRoomProfileIdx);
        if (roomChanged)
        {
            roomSubHpf.setHighPass (underworld ? 34.0f : 58.0f, 0.7071f);
            roomBoomDip.setPeak (underworld ? 215.0f : 265.0f, underworld ? -1.8f : -2.8f, 1.05f);
            roomLowShelf.setLowShelf (lowFreq, targetLowDb);
            roomMidPeak.setPeak (midFreq, targetMidDb, 0.95f);
            roomHighShelf.setHighShelf (highFreq, targetHighDb);
            // Capa 1: Low-End Phase Shield en FAR (145 Hz en Alley, 120 Hz en Underworld)
            const float farCut = underworld ? 120.0f : 145.0f;
            farPhaseHpf.setHighPass (farCut, 0.7071f);
            farDirHpf.setHighPass   (farCut, 0.7071f);
        }

        if (roomChanged || std::abs (airTail - lastRoomProfileAir) > 0.004f)
        {
            const float effRt60 = baseRt60 * (0.85f + airTail * 0.45f);
            const float effDamp = std::clamp (damp44 - airTail * 0.14f, 0.06f, 0.85f);
            roomFdn.setProfile (underworld ? subwayDelays : alleyDelays,
                                effRt60, effDamp, underworld ? 0.82f : 0.38f, lfCutHz);
            lastRoomProfileIdx = cfg.roomIdx;
            lastRoomProfileAir = airTail;
        }

        if (lastHarmSubRoom != cfg.roomIdx)
        {
            harmSubLpf.setLowPass (underworld ? 2450.0f : 3400.0f, 0.75f);
            lastHarmSubRoom = cfg.roomIdx;
        }

        const float fs = static_cast<float> (sr);
        const float oneMinusErDamp = 1.0f - erDampCoeff;
        const float roomDiffAmt = underworld ? 0.62f : 0.38f;
        const float wallRef     = underworld ? 0.84f : 0.68f;

        const float roomW = underworld ? 11.5f : 9.5f;
        const float roomD = underworld ? 42.0f : 30.0f;
        const float roomH = underworld ? 5.2f  : 14.0f;
        const float speed = 343.0f;
        const float critDistM = roomD * (underworld ? 0.18f : 0.28f);

        std::uint8_t effectiveMask = cfg.soloMask;
        if (cfg.modeIdx == 0) effectiveMask &= static_cast<std::uint8_t> (~0x01u);
        const bool anySoloActive = (effectiveMask != 0);

        std::array<float, 4> distMeters {}, targetPanL {}, targetPanR {}, targetDelay {}, targetGain {}, targetMicY {};
        std::array<float, 4> targetDirW {}, targetAmbW {}, targetWallDelayL {}, targetWallDelayR {}, targetWallGainL {}, targetWallGainR {};

        const float pairW = std::clamp (cfg.pairSpread, 0.0f, 1.5f);
        std::array<std::array<float, 6>, 4> targetStandEr {};
        const float ceilImageZ  = std::max (1.6f, 2.0f * roomH - 2.6f);
        constexpr float floorImageZ = 2.6f;

        for (size_t s = 0; s < 4; ++s)
        {
            const bool mutedByReverb = (cfg.modeIdx == 0 && s == 0);
            const bool bitSet        = ((effectiveMask >> s) & 0x01u) != 0;
            const bool mutedBySolo   = anySoloActive && (! bitSet);

            targetGain[s] = (mutedBySolo || mutedByReverb) ? 0.0f : cfg.micGain[s];
            targetMicY[s] = cfg.micY[s];

            const float depthFactor = juce::jmap (cfg.micY[s], 0.0f, 1.0f, 0.55f, 1.0f);
            const float mx = cfg.micX[s] * (roomW * 0.44f) * depthFactor;
            const float my = juce::jmap (cfg.micY[s], 0.0f, 1.0f, 0.45f, roomD * 0.65f);
            distMeters[s] = std::hypot (mx, my);

            // Reflexiones tempranas 3D de 1er orden independientes por atril (paredes, piso, techo y fondo)
            const float dLW  = std::hypot (roomW + mx, my);
            const float dRW  = std::hypot (roomW - mx, my);
            const float dFl  = std::hypot (distMeters[s], floorImageZ);
            const float dCl  = std::hypot (distMeters[s], ceilImageZ);
            const float dBkL = std::hypot (mx + roomW * 0.20f, std::max (2.0f, 2.0f * roomD - my));
            const float dBkR = std::hypot (mx - roomW * 0.20f, std::max (2.0f, 2.0f * roomD - my));

            targetStandEr[s] = {
                (dLW  / speed) * fs, (dRW  / speed) * fs,
                (dFl  / speed) * fs, (dCl  / speed) * fs,
                (dBkL / speed) * fs, (dBkR / speed) * fs
            };

            const float dcFactor = distMeters[s] / std::max (1.0f, critDistM);
            const float rawDirW  = 1.0f / (1.0f + dcFactor * (s == 0 ? 0.48f : 0.92f));
            // Piso sutil (0.42) en FAR L/R para que no se apaguen al fondo sin alterar presets
            targetDirW[s] = (s >= 2) ? std::max (0.42f, rawDirW) : rawDirW;
            targetAmbW[s] = std::clamp (0.22f + (1.0f - rawDirW) * 1.20f, 0.18f, 1.40f);

            const float distWallL = std::max (0.45f, (roomW * 0.5f) + mx);
            const float distWallR = std::max (0.45f, (roomW * 0.5f) - mx);
            const float latBase   = underworld ? 0.34f : 0.38f;
            targetWallDelayL[s] = ((distMeters[s] + distWallL * 1.25f) / speed) * fs;
            targetWallDelayR[s] = ((distMeters[s] + distWallR * 1.25f) / speed) * fs;
            targetWallGainL[s]  = latBase / (1.0f + distWallL * 0.32f);
            targetWallGainR[s]  = latBase / (1.0f + distWallR * 0.32f);

            const float panScale = (s == 0) ? 0.55f : (s == 1 ? 0.72f : 0.96f);
            const float pan = std::clamp (cfg.micX[s] * panScale, -0.98f, 0.98f);
            const float ang = (pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
            targetPanL[s] = std::cos (ang) * 1.414f;
            targetPanR[s] = std::sin (ang) * 1.414f;

            // Capa 2: En PHASE SAFE, FAR L/R usan un micro-offset complementario de MicroShift
            // (8.5 ms vs 13.5 ms escalado por pairW) + micro-pitch opuesto para abrir senales mono sin comb-filter!
            // En FREE DELAY, conservan la distancia fisica real de cada atril (ideal para asimetria L/R manual).
            if (cfg.phaseSafe)
            {
                if (s == 2)      targetDelay[s] = (0.0085f * std::clamp (pairW, 0.25f, 1.5f)) * fs;
                else if (s == 3) targetDelay[s] = (0.0135f * std::clamp (pairW, 0.25f, 1.5f)) * fs;
                else             targetDelay[s] = 0.0f;
            }
            else
            {
                targetDelay[s] = (distMeters[s] / speed) * fs;
            }
        }

        // Suma aditiva pura de consola: subir 2:HARM o 3/4:FAR nunca baja la presencia de 1:CORE!
        constexpr float targetSumNorm = 1.0f;

        const float proxDb = juce::jmap (std::clamp (distMeters[0], 0.45f, 2.0f), 0.45f, 2.0f, 2.4f, 0.0f);
        if (std::abs (proxDb - lastProxDb) > 0.05f)
        {
            mainProxShelf.setLowShelf (130.0f, proxDb);
            lastProxDb = proxDb;
        }

        if (! smoothInitialized)
        {
            smDelay = targetDelay; smPanL = targetPanL; smPanR = targetPanR;
            smGain  = targetGain;  smMicY = targetMicY;
            smDirW  = targetDirW;  smAmbW = targetAmbW;
            smWallDelayL = targetWallDelayL; smWallDelayR = targetWallDelayR;
            smWallGainL  = targetWallGainL;  smWallGainR  = targetWallGainR;
            smStandEr    = targetStandEr;    smSumNorm    = targetSumNorm;
            smoothInitialized = true;
        }

        const int numSamples = buffer.getNumSamples();
        const float polaritySign = cfg.phaseInvert ? -1.0f : 1.0f;
        const float outGainSign  = polaritySign * 1.32f;
        const float mainAirMaxCoeff = mainAirCoeffCached;
        const float farAirMaxCoeff  = underworld ? farAirSubwayCoeff : farAirAlleyCoeff;
        // LFOs de FAR con tasas primas distintas a Cyber Chorus (Capa 3 Anti-Phase)
        const float lfoIncL = juce::MathConstants<float>::twoPi * 0.31f / fs;
        const float lfoIncR = juce::MathConstants<float>::twoPi * 0.53f / fs;
        const float modDepthSamps = (underworld ? 0.00055f : 0.00038f) * fs;
        const float mainCloseAmbFloor = underworld ? 0.14f : 0.08f;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;

        const bool stand0Active  = (targetGain[0] > 0.0005f || smGain[0] > 0.0005f);
        const bool stand1Active  = (targetGain[1] > 0.0005f || smGain[1] > 0.0005f);
        const bool stand2Active  = (targetGain[2] > 0.0005f || smGain[2] > 0.0005f);
        const bool stand3Active  = (targetGain[3] > 0.0005f || smGain[3] > 0.0005f);
        const bool subFlipActive = stand1Active && cfg.mic2Flipped;
        const bool farRevActive  = cfg.farFlipped && (stand2Active || stand3Active);
        const bool anyRoomFar    = (! cfg.farFlipped) && (stand2Active || stand3Active);
        const bool anyAmbActive  = (stand1Active && ! cfg.mic2Flipped) || stand2Active || stand3Active || cfg.freezeOn;
        const bool needRoomFdn   = anyRoomFar || cfg.freezeOn || (stand1Active && ! cfg.mic2Flipped)
                                || (stand0Active && (targetMicY[0] > 0.04f || mainCloseAmbFloor > 0.01f));

        if (farRevActive)
        {
            if (! wasRevActive) { farReverse.ensureCleared(); wasRevActive = true; }
        }
        else
        {
            if (wasRevActive) { farReverse.beginProgressiveClear(); wasRevActive = false; }
            farReverse.stepProgressiveClear (1024);
        }

        // Ratios de micro-pitch para Stand 2 (DETUNE Discord o FLIP -1 OCT SUB)
        const float spreadDet = 0.0052f + std::abs (cfg.micX[1]) * 0.011f * pairW;
        const float harmRatioL = cfg.mic2Flipped ? (0.50f * (1.0f + spreadDet * 0.25f)) : (1.0f + spreadDet * 1.15f);
        const float harmRatioR = cfg.mic2Flipped ? (0.50f * (1.0f - spreadDet * 0.25f)) : (1.0f - spreadDet * 1.15f);
        const int   stand2Mode = std::clamp (cfg.mic2HarmMode, 0, 2); // 0: DETUNE, 1: CYBER CHORUS, 2: CYBER SLAP

        // Capa 2: MicroShift opuesto para FAR L (+cents) y FAR R (-cents) -> destruye comb-filtering estatico!
        const float farMicroAmt   = std::clamp (0.0038f + 0.0028f * pairW, 0.0025f, 0.0085f); // ~6.5..14.5 cents
        const float farMicroRatioL = 1.0f + farMicroAmt;
        const float farMicroRatioR = 1.0f - farMicroAmt;

        // Capa 4: Ventanas de reversa para Atriles 3 & 4 con asimetria fija (1.075x en R) para anchura en mono
        auto computeRevWinMs = [&] (float micYVal, float asymMul) noexcept -> float
        {
            if (cfg.delaySync)
            {
                const double bpm = std::clamp (cfg.hostBpm, 50.0, 220.0);
                const float beatMs = static_cast<float> (60000.0 / bpm);
                float baseMs = beatMs * 0.50f;
                if (micYVal < 0.33f)      baseMs = beatMs * 0.25f;
                else if (micYVal >= 0.66f) baseMs = beatMs * 0.75f;
                return std::clamp (baseMs * asymMul, 70.0f, 315.0f);
            }
            return std::clamp (juce::jmap (micYVal, 0.0f, 1.0f, 70.0f, 300.0f) * asymMul, 70.0f, 315.0f);
        };

        const float revWinSampsL = farReverse.computeWindowSamples (computeRevWinMs (cfg.micY[2], 1.000f));
        const float revWinSampsR = farReverse.computeWindowSamples (computeRevWinMs (cfg.micY[3], 1.075f));
        const float invRevWinL   = 1.0f / revWinSampsL;
        const float invRevWinR   = 1.0f / revWinSampsR;

        bool needsSmoothing = (std::abs (targetSumNorm - smSumNorm) > 1.0e-4f);
        if (! needsSmoothing)
        {
            for (size_t s = 0; s < 4; ++s)
            {
                if (std::abs (targetDelay[s] - smDelay[s]) > 1.0e-3f
                    || std::abs (targetPanL[s] - smPanL[s]) > 1.0e-4f
                    || std::abs (targetPanR[s] - smPanR[s]) > 1.0e-4f
                    || std::abs (targetGain[s] - smGain[s]) > 1.0e-4f
                    || std::abs (targetMicY[s] - smMicY[s]) > 1.0e-4f
                    || std::abs (targetWallDelayL[s] - smWallDelayL[s]) > 1.0e-3f
                    || std::abs (targetWallDelayR[s] - smWallDelayR[s]) > 1.0e-3f)
                {
                    needsSmoothing = true;
                    break;
                }
            }
        }
        if (! needsSmoothing)
        {
            for (size_t s = 0; s < 4 && ! needsSmoothing; ++s)
                for (size_t e = 0; e < 6; ++e)
                    if (std::abs (targetStandEr[s][e] - smStandEr[s][e]) > 1.0e-3f) { needsSmoothing = true; break; }
        }
        if (! needsSmoothing)
        {
            smDelay = targetDelay; smPanL = targetPanL; smPanR = targetPanR;
            smGain  = targetGain;  smMicY = targetMicY;
            smDirW  = targetDirW;  smAmbW = targetAmbW;
            smWallDelayL = targetWallDelayL; smWallDelayR = targetWallDelayR;
            smWallGainL  = targetWallGainL;  smWallGainR  = targetWallGainR;
            smStandEr    = targetStandEr;    smSumNorm    = targetSumNorm;
        }

        auto* left  = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);
        float* erBufL = erStorage.data();
        float* erBufR = erBufL + erBufSize;

        const float oneMinusTransF = 1.0f - transFastCoeff;
        const float oneMinusTransS = 1.0f - transSlowCoeff;
        const bool doMainStereo = cfg.mainStereo;
        const bool doDeMud      = cfg.deMudOn;
        const bool doParCrush   = cfg.roomParallelCrush && (cfg.roomParallelAmt > 0.001f);
        const bool doMainPar    = cfg.mainParallelCrush && (cfg.roomParallelAmt > 0.001f) && stand0Active;
        const bool doFreeze     = cfg.freezeOn;
        const int  srcMode      = cfg.sourceIdx;

        const bool doMic2Eq     = stand1Active && mic2Eq.isActive();
        const bool doMic3Eq     = stand2Active && mic3Eq.isActive();
        const bool doMic4Eq     = stand3Active && mic4Eq.isActive();

        const float roomAtk     = std::clamp (cfg.roomAttack, 0.0f, 1.0f);
        const float atkRampSec  = 0.015f + std::pow (roomAtk, 1.30f) * 0.165f;
        const float atkRampInc  = 1.0f / std::max (16.0f, atkRampSec * fs);
        const float atkMinGain  = 1.0f - 0.88f * roomAtk;

        // Mini-bloques de 64 muestras (vive en cache L1)
        const bool captureMainTap = (mainTapOut != nullptr)
                                 && (cfg.modeIdx == 1)
                                 && (mainTapOut->getNumChannels() >= 2)
                                 && (mainTapOut->getNumSamples() >= numSamples);
        float* mainTapL = captureMainTap ? mainTapOut->getWritePointer (0) : nullptr;
        float* mainTapR = captureMainTap ? mainTapOut->getWritePointer (1) : nullptr;

        constexpr int kChunk = 64;
        alignas(16) float mainBufL[kChunk], mainBufR[kChunk];
        alignas(16) float ambBufL[kChunk],  ambBufR[kChunk];
        alignas(16) float subBufL[kChunk],  subBufR[kChunk];
        alignas(16) float mic2BufL[kChunk], mic2BufR[kChunk];
        alignas(16) float mic3Buf[kChunk],  mic3PanLG[kChunk], mic3PanRG[kChunk];
        alignas(16) float mic4Buf[kChunk],  mic4PanLG[kChunk], mic4PanRG[kChunk];
        alignas(16) float fdnInBufL[kChunk],  fdnInBufR[kChunk];
        alignas(16) float fdnOutBufL[kChunk], fdnOutBufR[kChunk];
        alignas(16) float dryRefBuf[kChunk], normBuf[kChunk];

        const bool isMonoSrcFold = ((srcMode == 0 && ! doMainStereo) || srcMode == 4 || srcMode == 6 || srcMode == 8 || srcMode == 10 || srcMode == 11 || srcMode == 12);

        for (int offset = 0; offset < numSamples; offset += kChunk)
        {
            const int chunk = std::min (kChunk, numSamples - offset);

            // Fase 1: Preparar senal fuente y correr Difusor + FDN SIMD en bloque de 64 muestras (100% registros CPU!)
            if (needRoomFdn)
            {
                for (int k = 0; k < chunk; ++k)
                {
                    const float dL = left[offset + k];
                    const float dR = right[offset + k];
                    if (isMonoSrcFold)
                        fdnInBufL[k] = fdnInBufR[k] = 0.5f * (dL + dR);
                    else
                    {
                        fdnInBufL[k] = dL;
                        fdnInBufR[k] = dR;
                    }
                }
                roomDiffuser.processStereoBlock (fdnInBufL, fdnInBufR, chunk, roomDiffAmt);
                roomFdn.processBlock (fdnInBufL, fdnInBufR, fdnOutBufL, fdnOutBufR, chunk, doFreeze);
            }
            else
            {
                std::memset (fdnOutBufL, 0, static_cast<size_t> (chunk) * sizeof (float));
                std::memset (fdnOutBufR, 0, static_cast<size_t> (chunk) * sizeof (float));
            }

            for (int k = 0; k < chunk; ++k)
            {
                const int i = offset + k;

                if (needsSmoothing)
                {
                    for (size_t s = 0; s < 4; ++s)
                    {
                        smDelay[s]      += smoothCoeff * (targetDelay[s]      - smDelay[s]);
                        smPanL[s]       += smoothCoeff * (targetPanL[s]       - smPanL[s]);
                        smPanR[s]       += smoothCoeff * (targetPanR[s]       - smPanR[s]);
                        smGain[s]       += smoothCoeff * (targetGain[s]       - smGain[s]);
                        smMicY[s]       += smoothCoeff * (targetMicY[s]       - smMicY[s]);
                        smDirW[s]       += smoothCoeff * (targetDirW[s]       - smDirW[s]);
                        smAmbW[s]       += smoothCoeff * (targetAmbW[s]       - smAmbW[s]);
                        smWallDelayL[s] += smoothCoeff * (targetWallDelayL[s] - smWallDelayL[s]);
                        smWallDelayR[s] += smoothCoeff * (targetWallDelayR[s] - smWallDelayR[s]);
                        smWallGainL[s]  += smoothCoeff * (targetWallGainL[s]  - smWallGainL[s]);
                        smWallGainR[s]  += smoothCoeff * (targetWallGainR[s]  - smWallGainR[s]);
                    }
                    for (size_t s = 0; s < 4; ++s)
                        for (size_t e = 0; e < 6; ++e)
                            smStandEr[s][e] += smoothCoeff * (targetStandEr[s][e] - smStandEr[s][e]);
                    smSumNorm += smoothCoeff * (targetSumNorm - smSumNorm);
                }

                lfoPhaseL += lfoIncL; if (lfoPhaseL >= twoPi) lfoPhaseL -= twoPi;
                lfoPhaseR += lfoIncR; if (lfoPhaseR >= twoPi) lfoPhaseR -= twoPi;

                const float dryL = left[i];
                const float dryR = right[i];
                dryRefBuf[k] = 0.5f * (std::abs (dryL) + std::abs (dryR));
                normBuf[k]   = smSumNorm * outGainSign;

                float srcL = dryL, srcR = dryR;
                if (isMonoSrcFold)
                {
                    srcL = srcR = 0.5f * (dryL + dryR);
                }

                erBufL[erWritePos] = srcL;
                erBufR[erWritePos] = srcR;

                if (farRevActive)
                    farReverse.pushStereo (srcL, srcR);

                // Capa 2: Prepara bus directo MicroShift para FAR L (+cents) y FAR R (-cents)
                float msFarL = 0.0f, msFarR = 0.0f;
                if (anyRoomFar)
                {
                    const float modL = CyberDspFast::fastSin (lfoPhaseL) * modDepthSamps;
                    const float modR = CyberDspFast::fastSin (lfoPhaseR) * modDepthSamps;
                    const float rawFarL = 0.65f * readFracPtr (erBufL, smDelay[2] + modL)
                                        + 0.35f * readFracPtr (erBufR, smDelay[2] + modL);
                    const float rawFarR = 0.35f * readFracPtr (erBufL, smDelay[3] + modR)
                                        + 0.65f * readFracPtr (erBufR, smDelay[3] + modR);

                    farMicroShift.processStereoSample (rawFarL, rawFarR, farMicroRatioL, farMicroRatioR, msFarL, msFarR);
                }

                const float fdnL = fdnOutBufL[k];
                const float fdnR = fdnOutBufR[k];
                const float ceilW = underworld ? 0.30f : 0.07f;

                float mL = 0.0f, mR = 0.0f;
                float aL = 0.0f, aR = 0.0f;
                float sSubL = 0.0f, sSubR = 0.0f;

                // ATRIL 1: CORE (Reflexiones 3D independientes + graves solidos en mono)
                if (stand0Active)
                {
                    const float g = smGain[0] * smDirW[0];
                    const float yDist = smMicY[0];
                    const float dirW = juce::jmap (yDist, 0.0f, 1.0f, 0.98f, 0.34f);
                    const float ambW = juce::jmap (yDist, 0.0f, 1.0f, mainCloseAmbFloor, 0.72f) * smAmbW[0];

                    float dirL = mainProxShelf.processSample (0, readFracPtr (erBufL, smDelay[0]));
                    float dirR = mainProxShelf.processSample (1, readFracPtr (erBufR, smDelay[0]));

                    const float mainAirCoeff = yDist * mainAirMaxCoeff;
                    mainAirLpL = dirL * (1.0f - mainAirCoeff) + mainAirLpL * mainAirCoeff;
                    mainAirLpR = dirR * (1.0f - mainAirCoeff) + mainAirLpR * mainAirCoeff;
                    dirL = mainAirLpL;
                    dirR = mainAirLpR;

                    const float latScale = juce::jmap (yDist, 0.0f, 1.0f, 0.14f, 0.48f);
                    const float latL = readFracPtr (erBufL, smWallDelayL[0]) * smWallGainL[0] * latScale;
                    const float latR = readFracPtr (erBufR, smWallDelayR[0]) * smWallGainR[0] * latScale;

                    float er0L = 0.0f, er0R = 0.0f;
                    if (needRoomFdn)
                    {
                        const auto& e0 = smStandEr[0];
                        const float rLW = readFracPtr (erBufL, e0[0]);
                        const float rRW = readFracPtr (erBufR, e0[1]);
                        const float rFlL = readFracPtr (erBufL, e0[2]);
                        const float rFlR = readFracPtr (erBufR, e0[2]);
                        const float rClL = readFracPtr (erBufL, e0[3]);
                        const float rClR = readFracPtr (erBufR, e0[3]);
                        const float rBkL = readFracPtr (erBufL, e0[4]);
                        const float rBkR = readFracPtr (erBufR, e0[5]);

                        const float raw0L = ((rLW * 0.48f + rRW * 0.28f) + rFlL * 0.26f + rClR * ceilW + rBkL * 0.20f) * wallRef;
                        const float raw0R = ((rRW * 0.48f + rLW * 0.28f) + rFlR * 0.26f + rClL * ceilW + rBkR * 0.20f) * wallRef;
                        standErLpL[0] = raw0L * oneMinusErDamp + standErLpL[0] * erDampCoeff;
                        standErLpR[0] = raw0R * oneMinusErDamp + standErLpR[0] * erDampCoeff;
                        er0L = standErLpL[0];
                        er0R = standErLpR[0];
                    }

                    float sL = dirL * dirW + latL + (er0L * 0.68f + fdnL * 0.50f) * ambW;
                    float sR = dirR * dirW + latR + (er0R * 0.68f + fdnR * 0.50f) * ambW;

                    if (! doMainStereo)
                        sL = sR = 0.5f * (sL + sR);

                    mL = sL * smPanL[0] * g;
                    mR = sR * smPanR[0] * g;
                }

                // ATRIL 2: 2:HARM v1.1
                // Normal: 0: DETUNE (Discord) | 1: CYBER CHORUS | 2: CYBER SLAP
                // FLIP:   -1 OCT SUB (Mono-centered bajo 120 Hz!)
                if (stand1Active)
                {
                    const float g = smGain[1] * 0.88f;
                    const float yDist = smMicY[1];
                    float hL = 0.0f, hR = 0.0f;

                    if (cfg.mic2Flipped)
                    {
                        // FLIP: -1 OCT SUB con Capa 3 (Subs < 120 Hz centrados en mono puro!)
                        const float preDelaySamps = juce::jmap (yDist, 0.0f, 1.0f, 0.002f, 0.028f) * fs;
                        const float feedL = readFracPtr (erBufL, preDelaySamps);
                        const float feedR = readFracPtr (erBufR, preDelaySamps);
                        harmShifter.processStereoSample (feedL, feedR, harmRatioL, harmRatioR, hL, hR);

                        hL = harmSubLpf.processSample (0, hL);
                        hR = harmSubLpf.processSample (1, hR);

                        if (underworld)
                        {
                            hL = CyberDspFast::fastTanh (hL * 1.48f) * 0.78f;
                            hR = CyberDspFast::fastTanh (hR * 1.48f) * 0.78f;
                        }

                        // Mono-center por debajo de 120 Hz para cero cancelaciones en graves
                        subMonoLpL += subMonoLpCoeff * (hL - subMonoLpL);
                        subMonoLpR += subMonoLpCoeff * (hR - subMonoLpR);
                        const float monoSub = 0.5f * (subMonoLpL + subMonoLpR);
                        const float hiSubL  = hL - subMonoLpL;
                        const float hiSubR  = hR - subMonoLpR;
                        const float subSideW = std::clamp (pairW * 0.45f, 0.0f, 0.70f);
                        const float hiMid  = 0.5f * (hiSubL + hiSubR);
                        const float hiSide = 0.5f * (hiSubL - hiSubR) * subSideW;
                        hL = monoSub + hiMid + hiSide;
                        hR = monoSub + hiMid - hiSide;

                        // En -1 OCT sale por su bus paralelo limpio (inmune a DE-MUD 175 Hz y roomSubHpf)
                        if (doMic2Eq)
                        {
                            mic2BufL[k] = hL * g;
                            mic2BufR[k] = hR * g;
                        }
                        else
                        {
                            sSubL = hL * g;
                            sSubR = hR * g;
                        }
                    }
                    else
                    {
                        if (stand2Mode == 0)
                        {
                            const float preDelaySamps = juce::jmap (yDist, 0.0f, 1.0f, 0.004f, 0.038f) * fs;
                            const float feedL = readFracPtr (erBufL, preDelaySamps);
                            const float feedR = readFracPtr (erBufR, preDelaySamps);
                            harmShifter.processStereoSample (feedL, feedR, harmRatioL, harmRatioR, hL, hR);

                            hL = harmHiHpf.processSample (0, hL) + fdnL * (0.26f * yDist);
                            hR = harmHiHpf.processSample (1, hR) + fdnR * (0.26f * yDist);
                        }
                        else if (stand2Mode == 1)
                        {
                            const float depthScale = juce::jmap (yDist, 0.0f, 1.0f, 0.45f, 1.25f);
                            cyberChorus.processStereoSample (srcL, srcR, depthScale, hL, hR);

                            hL = harmHiHpf.processSample (0, hL) + fdnL * (0.22f * yDist);
                            hR = harmHiHpf.processSample (1, hR) + fdnR * (0.22f * yDist);
                        }
                        else
                        {
                            const float baseSlapMs = juce::jmap (yDist, 0.0f, 1.0f, 36.0f, 132.0f);
                            const float offsetMs   = 11.0f * std::clamp (pairW, 0.15f, 1.5f);
                            const float slapSampsL = (baseSlapMs * 0.001f) * fs;
                            const float slapSampsR = ((baseSlapMs + offsetMs) * 0.001f) * fs;

                            float sTapL = readFracPtr (erBufL, slapSampsL);
                            float sTapR = readFracPtr (erBufR, slapSampsR);
                            hL = slapLpf.processSample (0, harmHiHpf.processSample (0, sTapL)) + fdnL * (0.28f * yDist);
                            hR = slapLpf.processSample (1, harmHiHpf.processSample (1, sTapR)) + fdnR * (0.28f * yDist);
                        }

                        const float wEff  = (stand2Mode == 1) ? std::max (0.35f, pairW) : pairW;
                        const float hMid  = 0.5f * (hL + hR);
                        const float hSide = 0.5f * (hL - hR) * wEff;
                        const float out2L = (hMid + hSide) * smPanL[1] * g;
                        const float out2R = (hMid - hSide) * smPanR[1] * g;
                        if (doMic2Eq)
                        {
                            mic2BufL[k] = out2L;
                            mic2BufR[k] = out2R;
                        }
                        else
                        {
                            aL += out2L;
                            aR += out2R;
                        }
                    }
                }

                // ATRIL 3: FAR L (Normal = MicroShift + Sala Lejana L Anti-Comb | FLIP = REVERSE L)
                if (stand2Active)
                {
                    float capL = 0.0f;
                    float g3   = 0.0f;
                    if (cfg.farFlipped)
                    {
                        g3   = smGain[2] * 0.90f;
                        capL = farReverse.readStandReverse (0, revWinSampsL, invRevWinL, underworld);
                    }
                    else
                    {
                        g3 = smGain[2] * 0.86f * smDirW[2];
                        const float yDist = smMicY[2];
                        const float farDirW = juce::jmap (yDist, 0.0f, 1.0f, 0.72f, 0.24f);
                        const float farAmbW = juce::jmap (yDist, 0.0f, 1.0f, 0.26f, 1.12f) * smAmbW[2];

                        float dirL = farDirHpf.processSample (0, msFarL);
                        const float fAir = juce::jmap (yDist, 0.0f, 1.0f, 0.0f, farAirMaxCoeff);
                        farAirLpL = dirL * (1.0f - fAir) + farAirLpL * fAir;
                        dirL = farAirLpL;

                        const float latL = (readFracPtr (erBufL, smWallDelayL[2]) * smWallGainL[2]
                                         + readFracPtr (erBufR, smWallDelayR[2]) * smWallGainR[2] * 0.55f)
                                         * juce::jmap (yDist, 0.0f, 1.0f, 0.35f, 1.05f);

                        const auto& e2 = smStandEr[2];
                        const float raw2L = ((readFracPtr (erBufL, e2[0]) * 0.48f + readFracPtr (erBufR, e2[1]) * 0.28f)
                                           + readFracPtr (erBufL, e2[2]) * 0.26f
                                           + readFracPtr (erBufR, e2[3]) * ceilW
                                           + readFracPtr (erBufL, e2[4]) * 0.20f) * wallRef;
                        standErLpL[2] = raw2L * oneMinusErDamp + standErLpL[2] * erDampCoeff;

                        float rL = farPhaseHpf.processSample (0, latL + (standErLpL[2] * 0.76f + fdnL * 0.98f) * farAmbW);

                        capL = farLDecor3.processSample (
                                   farLDecor2.processSample (
                                       farLDecor1.processSample (dirL * farDirW + rL)));
                    }

                    if (doMic3Eq)
                    {
                        mic3Buf[k]   = capL;
                        mic3PanLG[k] = smPanL[2] * g3;
                        mic3PanRG[k] = smPanR[2] * g3;
                    }
                    else
                    {
                        aL += capL * smPanL[2] * g3;
                        aR += capL * smPanR[2] * g3;
                    }
                }

                // ATRIL 4: FAR R (Normal = MicroShift + Sala Lejana R Anti-Comb | FLIP = REVERSE R)
                if (stand3Active)
                {
                    float capR = 0.0f;
                    float g4   = 0.0f;
                    if (cfg.farFlipped)
                    {
                        g4   = smGain[3] * 0.90f;
                        capR = farReverse.readStandReverse (1, revWinSampsR, invRevWinR, underworld);
                    }
                    else
                    {
                        g4 = smGain[3] * 0.86f * smDirW[3];
                        const float yDist = smMicY[3];
                        const float farDirW = juce::jmap (yDist, 0.0f, 1.0f, 0.72f, 0.24f);
                        const float farAmbW = juce::jmap (yDist, 0.0f, 1.0f, 0.26f, 1.12f) * smAmbW[3];

                        float dirR = farDirHpf.processSample (1, msFarR);
                        const float fAir = juce::jmap (yDist, 0.0f, 1.0f, 0.0f, farAirMaxCoeff);
                        farAirLpR = dirR * (1.0f - fAir) + farAirLpR * fAir;
                        dirR = farAirLpR;

                        const float latR = (readFracPtr (erBufR, smWallDelayR[3]) * smWallGainR[3]
                                         + readFracPtr (erBufL, smWallDelayL[3]) * smWallGainL[3] * 0.55f)
                                         * juce::jmap (yDist, 0.0f, 1.0f, 0.35f, 1.05f);

                        const auto& e3 = smStandEr[3];
                        const float raw3R = ((readFracPtr (erBufR, e3[1]) * 0.48f + readFracPtr (erBufL, e3[0]) * 0.28f)
                                           + readFracPtr (erBufR, e3[2]) * 0.26f
                                           + readFracPtr (erBufL, e3[3]) * ceilW
                                           + readFracPtr (erBufR, e3[5]) * 0.20f) * wallRef;
                        standErLpR[3] = raw3R * oneMinusErDamp + standErLpR[3] * erDampCoeff;

                        float rR = farPhaseHpf.processSample (1, latR + (standErLpR[3] * 0.76f + fdnR * 0.98f) * farAmbW);

                        capR = farRDecor3.processSample (
                                   farRDecor2.processSample (
                                       farRDecor1.processSample (dirR * farDirW + rR)));
                    }

                    if (doMic4Eq)
                    {
                        mic4Buf[k]   = capR;
                        mic4PanLG[k] = smPanL[3] * g4;
                        mic4PanRG[k] = smPanR[3] * g4;
                    }
                    else
                    {
                        aL += capR * smPanL[3] * g4;
                        aR += capR * smPanR[3] * g4;
                    }
                }

                // Si FREEZE esta activo y no hay atriles secundarios subidos, mantiene el pad congelado audible
                if (doFreeze && ! anyRoomFar && ! (stand1Active && ! cfg.mic2Flipped))
                {
                    aL += fdnL * 0.65f;
                    aR += fdnR * 0.65f;
                }

                mainBufL[k] = mL;
                mainBufR[k] = mR;
                ambBufL[k]  = aL;
                ambBufR[k]  = aR;
                subBufL[k]  = sSubL;
                subBufR[k]  = sSubR;

                erWritePos = (erWritePos + 1) & erMask;
                if (farRevActive) farReverse.advanceWrite();
            }

            // Aplicar EQ Grafico 6 Bandas + Lo-Fi Flavor independiente de Atriles 2, 3 y 4 (0% CPU si OFF!)
            if (doMic2Eq)
            {
                mic2Eq.processStereoBlock (mic2BufL, mic2BufR, chunk);
                if (cfg.mic2Flipped)
                {
                    for (int k = 0; k < chunk; ++k)
                    {
                        subBufL[k] += mic2BufL[k];
                        subBufR[k] += mic2BufR[k];
                    }
                }
                else
                {
                    for (int k = 0; k < chunk; ++k)
                    {
                        ambBufL[k] += mic2BufL[k];
                        ambBufR[k] += mic2BufR[k];
                    }
                }
            }

            if (doMic3Eq)
            {
                mic3Eq.processMonoBlock (mic3Buf, chunk);
                for (int k = 0; k < chunk; ++k)
                {
                    const float c = mic3Buf[k];
                    ambBufL[k] += c * mic3PanLG[k];
                    ambBufR[k] += c * mic3PanRG[k];
                }
            }

            if (doMic4Eq)
            {
                mic4Eq.processMonoBlock (mic4Buf, chunk);
                for (int k = 0; k < chunk; ++k)
                {
                    const float c = mic4Buf[k];
                    ambBufL[k] += c * mic4PanLG[k];
                    ambBufR[k] += c * mic4PanRG[k];
                }
            }

            // PAR CRUSH exclusivo en 1:CORE Mic (deja 2:HARM y 3/4:FAR 100% intactos!)
            if (doMainPar)
                mainCoreComp.processParallelCrushBlock (mainBufL, mainBufR, chunk, cfg.roomParallelAmt);

            // STAGE ATTACK: fade-in real sobre Mics 2-4 (ambiente y sub-octava) llegando a 1.000 exacto!
            if (roomAtk > 0.002f && (anyAmbActive || subFlipActive))
            {
                float lFast = atkFastEnv, lSlow = atkSlowEnv;
                float lPos  = atkFadePos, lGain = atkSmGain;
                bool  lArm  = atkArmed;

                const float lFAtk = atkFastCoeff, lFRel = atkFastRelCoeff;
                const float lSAtk = atkSlowCoeff, lSRel = atkSlowRelCoeff;
                const float lDipC = atkDipSmCoeff, lInc = atkRampInc, lMin = atkMinGain;

                for (int k = 0; k < chunk; ++k)
                {
                    const float x = dryRefBuf[k];
                    lFast += ((x > lFast) ? lFAtk : lFRel) * (x - lFast);
                    lSlow += ((x > lSlow) ? lSAtk : lSRel) * (x - lSlow);

                    if (lArm)
                    {
                        if (lFast > 0.012f && lFast > lSlow * 1.55f + 0.008f)
                        {
                            lPos = 0.0f;
                            lArm = false;
                        }
                    }
                    else if (lFast <= lSlow * 1.12f + 0.004f)
                    {
                        lArm = true;
                    }

                    if (lPos < 1.0f)
                        lPos = std::min (1.0f, lPos + lInc);

                    const float curve   = lPos * lPos * (3.0f - 2.0f * lPos);
                    const float targetG = lMin + (1.0f - lMin) * curve;
                    lGain = (targetG < lGain) ? (lGain + lDipC * (targetG - lGain)) : targetG;

                    if (anyAmbActive)  { ambBufL[k] *= lGain; ambBufR[k] *= lGain; }
                    if (subFlipActive) { subBufL[k] *= lGain; subBufR[k] *= lGain; }
                }

                atkFastEnv = lFast; atkSlowEnv = lSlow;
                atkFadePos = lPos;  atkSmGain  = lGain;
                atkArmed   = lArm;
            }
            else if (roomAtk <= 0.002f)
            {
                atkFadePos = 1.0f;
                atkSmGain  = 1.0f;
                atkArmed   = true;
            }

            if (anyAmbActive)
            {
                for (int k = 0; k < chunk; ++k)
                {
                    const float absL = std::abs (ambBufL[k]);
                    const float absR = std::abs (ambBufR[k]);
                    ambTransFastL = transFastCoeff * absL + oneMinusTransF * ambTransFastL;
                    ambTransSlowL = transSlowCoeff * absL + oneMinusTransS * ambTransSlowL;
                    ambTransFastR = transFastCoeff * absR + oneMinusTransF * ambTransFastR;
                    ambTransSlowR = transSlowCoeff * absR + oneMinusTransS * ambTransSlowR;

                    ambBufL[k] /= (1.0f + std::max (0.0f, ambTransFastL - ambTransSlowL) * 1.40f);
                    ambBufR[k] /= (1.0f + std::max (0.0f, ambTransFastR - ambTransSlowR) * 1.40f);
                }

                roomWetCleaner.processStereoBlock (ambBufL, ambBufR, dryRefBuf, chunk);

                roomSubHpf.processStereoBlock       (ambBufL, ambBufR, chunk);
                roomBoomDip.processStereoBlock      (ambBufL, ambBufR, chunk);
                roomLowShelf.processStereoBlock     (ambBufL, ambBufR, chunk);
                roomMidPeak.processStereoBlock      (ambBufL, ambBufR, chunk);
                roomHighShelf.processStereoBlock    (ambBufL, ambBufR, chunk);
                roomAirTailShelf.processStereoBlock (ambBufL, ambBufR, chunk);

                if (doDeMud)
                {
                    deMudHpf.processStereoBlock (ambBufL, ambBufR, chunk);
                    deMudDip.processStereoBlock (ambBufL, ambBufR, chunk);
                }

                if (doParCrush)
                    roomAmbComp.processParallelCrushBlock (ambBufL, ambBufR, chunk, cfg.roomParallelAmt);

                if (captureMainTap)
                {
                    for (int k = 0; k < chunk; ++k)
                    {
                        const float sc = normBuf[k];
                        mainTapL[offset + k] = mainBufL[k] * sc;
                        mainTapR[offset + k] = mainBufR[k] * sc;
                        left[offset + k]     = (mainBufL[k] + ambBufL[k] + subBufL[k]) * sc;
                        right[offset + k]    = (mainBufR[k] + ambBufR[k] + subBufR[k]) * sc;
                    }
                }
                else
                {
                    for (int k = 0; k < chunk; ++k)
                    {
                        const float sc = normBuf[k];
                        left[offset + k]  = (mainBufL[k] + ambBufL[k] + subBufL[k]) * sc;
                        right[offset + k] = (mainBufR[k] + ambBufR[k] + subBufR[k]) * sc;
                    }
                }
            }
            else
            {
                if (subFlipActive)
                {
                    if (captureMainTap)
                    {
                        for (int k = 0; k < chunk; ++k)
                        {
                            const float sc = normBuf[k];
                            mainTapL[offset + k] = mainBufL[k] * sc;
                            mainTapR[offset + k] = mainBufR[k] * sc;
                            left[offset + k]     = (mainBufL[k] + subBufL[k]) * sc;
                            right[offset + k]    = (mainBufR[k] + subBufR[k]) * sc;
                        }
                    }
                    else
                    {
                        for (int k = 0; k < chunk; ++k)
                        {
                            const float sc = normBuf[k];
                            left[offset + k]  = (mainBufL[k] + subBufL[k]) * sc;
                            right[offset + k] = (mainBufR[k] + subBufR[k]) * sc;
                        }
                    }
                }
                else if (captureMainTap)
                {
                    for (int k = 0; k < chunk; ++k)
                    {
                        const float sc = normBuf[k];
                        const float oL = mainBufL[k] * sc;
                        const float oR = mainBufR[k] * sc;
                        mainTapL[offset + k] = oL;
                        mainTapR[offset + k] = oR;
                        left[offset + k]     = oL;
                        right[offset + k]    = oR;
                    }
                }
                else
                {
                    for (int k = 0; k < chunk; ++k)
                    {
                        const float sc = normBuf[k];
                        left[offset + k]  = mainBufL[k] * sc;
                        right[offset + k] = mainBufR[k] * sc;
                    }
                }
            }
        }
    }

    void processGlitchChamber (const juce::AudioBuffer<float>& feedBuffer,
                               juce::AudioBuffer<float>& outputBuffer,
                               juce::AudioBuffer<float>& scratchBuffer,
                               bool enabled, int modeIdx, float sendMix,
                               float decayFb, float timeOrPreMs, float stereoWidth,
                               bool syncToBpm, double hostBpm, float extraPreDelayMs,
                               bool freezeOn, bool underworldMode = false,
                               bool parCrushOn = false, float parCrushAmt = 0.0f) noexcept
    {
        glitchRack.process (feedBuffer, outputBuffer, scratchBuffer,
                            enabled, modeIdx, sendMix, decayFb, timeOrPreMs, stereoWidth,
                            syncToBpm, hostBpm, extraPreDelayMs, freezeOn, underworldMode,
                            parCrushOn, parCrushAmt);
    }

private:
    void resetRoomScalarStates() noexcept
    {
        erWritePos = 0;
        smoothInitialized = false;
        smSumNorm = 1.0f;
        farLDecor1.reset(); farLDecor2.reset(); farLDecor3.reset();
        farRDecor1.reset(); farRDecor2.reset(); farRDecor3.reset();
        roomAmbComp.reset();
        mainCoreComp.reset();
        roomWetCleaner.reset();
        mic2Eq.reset();
        mic3Eq.reset();
        mic4Eq.reset();
        atkFastEnv = atkSlowEnv = 0.0f;
        atkFadePos = atkSmGain = 1.0f;
        atkArmed = true;
        mainProxShelf.reset(); farPhaseHpf.reset(); farDirHpf.reset();
        roomLowShelf.reset(); roomMidPeak.reset(); roomHighShelf.reset(); roomAirTailShelf.reset();
        roomBoomDip.reset(); roomSubHpf.reset(); deMudHpf.reset(); deMudDip.reset();
        harmSubLpf.reset(); harmHiHpf.reset(); slapLpf.reset();
        mainAirLpL = mainAirLpR = 0.0f;
        farAirLpL = farAirLpR = 0.0f;
        standErLpL.fill (0.0f); standErLpR.fill (0.0f);
        subMonoLpL = subMonoLpR = 0.0f;
        ambTransFastL = ambTransFastR = 0.0f;
        ambTransSlowL = ambTransSlowR = 0.0f;
    }

    void stepRoomProgressiveClear (size_t budget) noexcept
    {
        if (erClearCursor < erStorage.size())
        {
            const size_t n = std::min (budget, erStorage.size() - erClearCursor);
            std::memset (erStorage.data() + erClearCursor, 0, n * sizeof (float));
            erClearCursor += n;
            return;
        }
        roomDiffuser.stepProgressiveClear (budget);
        roomFdn.stepProgressiveClear (budget);
        farReverse.stepProgressiveClear (budget);
    }

    void ensureRoomCleared() noexcept
    {
        if (erClearCursor < erStorage.size())
        {
            std::memset (erStorage.data() + erClearCursor, 0, (erStorage.size() - erClearCursor) * sizeof (float));
            erClearCursor = erStorage.size();
        }
        roomDiffuser.ensureCleared();
        roomFdn.ensureCleared();
        farReverse.ensureCleared();
    }

    inline float readFracPtr (const float* buf, float delaySamples) const noexcept
    {
        const float d = std::clamp (delaySamples, 0.0f, static_cast<float> (erBufSize - 4));
        const auto dInt = static_cast<size_t> (d);
        const float frac = d - static_cast<float> (dInt);
        const size_t idx0 = (erWritePos - dInt) & erMask;
        const size_t idx1 = (idx0 - 1) & erMask;
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    double sr = 44100.0;
    float srScale44k = 1.0f;
    float erDampAlleyCoeff = 0.14f, erDampSubwayCoeff = 0.28f;
    float mainAirCoeffCached = 0.34f, farAirAlleyCoeff = 0.42f, farAirSubwayCoeff = 0.58f;
    float subMonoLpCoeff = 0.015f;
    size_t erBufSize = 8192, erMask = 8191, erWritePos = 0, erClearCursor = 0;
    std::vector<float> erStorage;

    float mainAirLpL = 0.0f, mainAirLpR = 0.0f;
    float farAirLpL = 0.0f, farAirLpR = 0.0f;
    std::array<float, 4> standErLpL {}, standErLpR {};
    float subMonoLpL = 0.0f, subMonoLpR = 0.0f;
    float transFastCoeff = 0.01f, transSlowCoeff = 0.001f;
    float ambTransFastL = 0.0f, ambTransFastR = 0.0f;
    float ambTransSlowL = 0.0f, ambTransSlowR = 0.0f;
    float atkFastCoeff = 0.01f, atkFastRelCoeff = 0.001f;
    float atkSlowCoeff = 0.001f, atkSlowRelCoeff = 0.0002f, atkDipSmCoeff = 0.006f;
    float atkFastEnv = 0.0f, atkSlowEnv = 0.0f, atkFadePos = 1.0f, atkSmGain = 1.0f;
    bool  atkArmed = true;
    float smSumNorm = 1.0f;
    bool wasRoomActive = false, wasRevActive = false;

    float lastProxDb = -99.0f, lastAirTail = -1.0f;
    int lastRoomProfileIdx = -1, lastHarmSubRoom = -1;
    float lastRoomProfileAir = -1.0f;
    float lfoPhaseL = 0.0f, lfoPhaseR = 1.5707963f;

    float smoothCoeff = 0.001f;
    bool smoothInitialized = false;
    std::array<float, 4> smDelay {}, smPanL {}, smPanR {}, smGain {}, smMicY {};
    std::array<float, 4> smDirW {}, smAmbW {};
    std::array<float, 4> smWallDelayL {}, smWallDelayR {}, smWallGainL {}, smWallGainR {};
    std::array<std::array<float, 6>, 4> smStandEr {};

    CyberAllPass1 farLDecor1, farLDecor2, farLDecor3;
    CyberAllPass1 farRDecor1, farRDecor2, farRDecor3;
    CyberStereoDiffuserN<4> roomDiffuser;
    CyberHadamardFDN roomFdn;
    DualTapPitchShifter harmShifter;
    PhaseLockedCyberMicroShift farMicroShift;
    CyberChorus4Voice cyberChorus;
    StereoBiquad harmSubLpf, harmHiHpf, slapLpf;
    DualReverseStandEngine farReverse;
    CyberGlitchDelayAndShimmer glitchRack;
    CyberWetCleaner roomWetCleaner;
    CyberDynamicsStage roomAmbComp, mainCoreComp;
    CyberStandLoFiEq mic2Eq, mic3Eq, mic4Eq;

    StereoBiquad mainProxShelf, farPhaseHpf, farDirHpf;
    StereoBiquad roomLowShelf, roomMidPeak, roomHighShelf, roomAirTailShelf;
    StereoBiquad roomBoomDip, roomSubHpf, deMudHpf, deMudDip;
};
