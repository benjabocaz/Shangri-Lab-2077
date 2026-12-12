#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <atomic>

#if defined(__ARM_NEON) || defined(__aarch64__)
 #include <arm_neon.h>
 #define SHANGRILAB2077_USE_NEON 1
#elif defined(__SSE__) || defined(_M_X64)
 #include <xmmintrin.h>
 #define SHANGRILAB2077_USE_SSE 1
#endif

//==============================================================================
// Vector SIMD Portable de 4 floats (Apple Silicon NEON / x86 SSE / Fallback)
// Acelera los FDN Hadamard de 8 lineas (2 registros SIMD4 en paralelo)
//==============================================================================
namespace Simd4
{
#if defined(SHANGRILAB2077_USE_NEON)
    struct Float4
    {
        float32x4_t v;

        static inline Float4 set1 (float x) noexcept                    { return { vdupq_n_f32 (x) }; }
        static inline Float4 set (float a, float b, float c, float d) noexcept
        {
            alignas(16) const float tmp[4] { a, b, c, d };
            return { vld1q_f32 (tmp) };
        }
        static inline Float4 load (const float* p) noexcept             { return { vld1q_f32 (p) }; }
        inline void store (float* p) const noexcept                     { vst1q_f32 (p, v); }

        static inline Float4 add (Float4 a, Float4 b) noexcept          { return { vaddq_f32 (a.v, b.v) }; }
        static inline Float4 sub (Float4 a, Float4 b) noexcept          { return { vsubq_f32 (a.v, b.v) }; }
        static inline Float4 mul (Float4 a, Float4 b) noexcept          { return { vmulq_f32 (a.v, b.v) }; }
        static inline Float4 fma (Float4 a, Float4 b, Float4 c) noexcept{ return { vfmaq_f32 (c.v, a.v, b.v) }; }
        static inline Float4 abs (Float4 a) noexcept                    { return { vabsq_f32 (a.v) }; }
        static inline Float4 selectGe (Float4 lhs, Float4 rhs, Float4 ifGe, Float4 ifLt) noexcept
        {
            return { vbslq_f32 (vcgeq_f32 (lhs.v, rhs.v), ifGe.v, ifLt.v) };
        }
    };
#elif defined(SHANGRILAB2077_USE_SSE)
    struct Float4
    {
        __m128 v;

        static inline Float4 set1 (float x) noexcept                    { return { _mm_set1_ps (x) }; }
        static inline Float4 set (float a, float b, float c, float d) noexcept
        {
            return { _mm_set_ps (d, c, b, a) };
        }
        static inline Float4 load (const float* p) noexcept             { return { _mm_loadu_ps (p) }; }
        inline void store (float* p) const noexcept                     { _mm_storeu_ps (p, v); }

        static inline Float4 add (Float4 a, Float4 b) noexcept          { return { _mm_add_ps (a.v, b.v) }; }
        static inline Float4 sub (Float4 a, Float4 b) noexcept          { return { _mm_sub_ps (a.v, b.v) }; }
        static inline Float4 mul (Float4 a, Float4 b) noexcept          { return { _mm_mul_ps (a.v, b.v) }; }
        static inline Float4 fma (Float4 a, Float4 b, Float4 c) noexcept{ return { _mm_add_ps (_mm_mul_ps (a.v, b.v), c.v) }; }
        static inline Float4 abs (Float4 a) noexcept                    { return { _mm_andnot_ps (_mm_set1_ps (-0.0f), a.v) }; }
        static inline Float4 selectGe (Float4 lhs, Float4 rhs, Float4 ifGe, Float4 ifLt) noexcept
        {
            const __m128 m = _mm_cmpge_ps (lhs.v, rhs.v);
            return { _mm_or_ps (_mm_and_ps (m, ifGe.v), _mm_andnot_ps (m, ifLt.v)) };
        }
    };
#else
    struct Float4
    {
        alignas(16) float v[4];

        static inline Float4 set1 (float x) noexcept                    { return {{ x, x, x, x }}; }
        static inline Float4 set (float a, float b, float c, float d) noexcept { return {{ a, b, c, d }}; }
        static inline Float4 load (const float* p) noexcept             { return {{ p[0], p[1], p[2], p[3] }}; }
        inline void store (float* p) const noexcept                     { p[0] = v[0]; p[1] = v[1]; p[2] = v[2]; p[3] = v[3]; }

        static inline Float4 add (Float4 a, Float4 b) noexcept          { return {{ a.v[0]+b.v[0], a.v[1]+b.v[1], a.v[2]+b.v[2], a.v[3]+b.v[3] }}; }
        static inline Float4 sub (Float4 a, Float4 b) noexcept          { return {{ a.v[0]-b.v[0], a.v[1]-b.v[1], a.v[2]-b.v[2], a.v[3]-b.v[3] }}; }
        static inline Float4 mul (Float4 a, Float4 b) noexcept          { return {{ a.v[0]*b.v[0], a.v[1]*b.v[1], a.v[2]*b.v[2], a.v[3]*b.v[3] }}; }
        static inline Float4 fma (Float4 a, Float4 b, Float4 c) noexcept{ return {{ a.v[0]*b.v[0]+c.v[0], a.v[1]*b.v[1]+c.v[1], a.v[2]*b.v[2]+c.v[2], a.v[3]*b.v[3]+c.v[3] }}; }
        static inline Float4 abs (Float4 a) noexcept                    { return {{ std::abs(a.v[0]), std::abs(a.v[1]), std::abs(a.v[2]), std::abs(a.v[3]) }}; }
        static inline Float4 selectGe (Float4 lhs, Float4 rhs, Float4 ifGe, Float4 ifLt) noexcept
        {
            return {{ lhs.v[0] >= rhs.v[0] ? ifGe.v[0] : ifLt.v[0],
                      lhs.v[1] >= rhs.v[1] ? ifGe.v[1] : ifLt.v[1],
                      lhs.v[2] >= rhs.v[2] ? ifGe.v[2] : ifLt.v[2],
                      lhs.v[3] >= rhs.v[3] ? ifGe.v[3] : ifLt.v[3] }};
        }
    };
#endif

    inline Float4 fastSin4 (Float4 phaseRad) noexcept
    {
        constexpr float pi    = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        const Float4 piV    = Float4::set1 (pi);
        const Float4 twoPiV = Float4::set1 (twoPi);
        const Float4 p = Float4::selectGe (phaseRad, piV, Float4::sub (phaseRad, twoPiV), phaseRad);

        const Float4 B = Float4::set1 (4.0f / pi);
        const Float4 C = Float4::set1 (-4.0f / (pi * pi));
        const Float4 P = Float4::set1 (0.225f);

        const Float4 y = Float4::fma (Float4::mul (C, p), Float4::abs (p), Float4::mul (B, p));
        return Float4::fma (P, Float4::sub (Float4::mul (y, Float4::abs (y)), y), y);
    }
}

namespace CyberDspFast
{
    inline float fastTanh (float x) noexcept
    {
        const float xc = std::clamp (x, -3.0f, 3.0f);
        const float x2 = xc * xc;
        return xc * (27.0f + x2) / (27.0f + 9.0f * x2);
    }

    // Aproximacion Pade exacta (<0.0001% error hasta 5 kHz @ 44.1k+) para barrido logaritmico del Phaser
    inline float fastTan (float x) noexcept
    {
        const float xc = std::clamp (x, -1.15f, 1.15f);
        const float x2 = xc * xc;
        return xc * (15.0f - x2) / (15.0f - 6.0f * x2);
    }

    inline float fastSin (float phaseRad) noexcept
    {
        constexpr float pi    = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        const float p = (phaseRad <= pi) ? phaseRad : (phaseRad - twoPi);

        constexpr float B = 4.0f / pi;
        constexpr float C = -4.0f / (pi * pi);
        constexpr float P = 0.225f;
        const float y = B * p + C * p * std::abs (p);
        return P * (y * std::abs (y) - y) + y;
    }

    inline float fastLog2 (float x) noexcept
    {
        const float xc = std::max (x, 1.0e-12f);
        std::uint32_t bits = 0;
        std::memcpy (&bits, &xc, sizeof (bits));
        const float expPart = static_cast<float> (static_cast<std::int32_t> (bits >> 23) - 127);
        bits = (bits & 0x007fffffu) | 0x3f800000u;
        float m = 1.0f;
        std::memcpy (&m, &bits, sizeof (m));
        const float f = m - 1.0f;
        return expPart + f * (1.4425449f + f * (-0.7181452f + f * (0.4575491f + f * (-0.2779053f + f * 0.0961797f))));
    }

    inline float fastExp2 (float x) noexcept
    {
        const float xc = std::clamp (x, -120.0f, 120.0f);
        const float fl = std::floor (xc);
        const int k = static_cast<int> (fl);
        const float f = xc - fl;
        const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0111222f)));
        const std::uint32_t scaleBits = static_cast<std::uint32_t> (k + 127) << 23;
        float scale = 1.0f;
        std::memcpy (&scale, &scaleBits, sizeof (scale));
        return p * scale;
    }

    inline float fastGainToDb (float lin) noexcept
    {
        return 6.020599913f * fastLog2 (std::max (lin, 1.0e-6f));
    }

    inline float fastDbToGain (float db) noexcept
    {
        return fastExp2 (std::clamp (db, -120.0f, 36.0f) * 0.1660964047f);
    }

    // Wavefolder suave sin clicks (pliega picos sobre +-1.0 de forma musical)
    inline float softWavefold (float x) noexcept
    {
        const float s = std::clamp (x, -4.5f, 4.5f);
        constexpr float pi = juce::MathConstants<float>::pi;
        // Sinusoide plegada via fastSin en [-pi, pi]
        float phase = s * 1.5707963f;
        while (phase >  pi) phase -= 2.0f * pi;
        while (phase < -pi) phase += 2.0f * pi;
        return fastSin (phase >= 0.0f ? phase : (phase + 2.0f * pi));
    }
}

//==============================================================================
// Filtro Biquad Estereo (Procesamiento por bloques en registros CPU)
//==============================================================================
class StereoBiquad
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        reset();
    }

    void reset()
    {
        z1 = { 0.0f, 0.0f };
        z2 = { 0.0f, 0.0f };
    }

    bool isActive() const noexcept { return active; }
    void setBypass() { active = false; b0 = 1.0f; b1 = b2 = a1 = a2 = 0.0f; }

    void setHighPass (float freq, float q = 0.7071f)
    {
        active = true;
        freq = std::clamp (freq, 18.0f, static_cast<float> (sr * 0.45));
        const float w0 = juce::MathConstants<float>::twoPi * freq / static_cast<float> (sr);
        const float cosw = std::cos (w0);
        const float alpha = std::sin (w0) / (2.0f * std::max (0.15f, q));
        setNormalized ((1.0f + cosw) * 0.5f, -(1.0f + cosw), (1.0f + cosw) * 0.5f,
                       1.0f + alpha, -2.0f * cosw, 1.0f - alpha);
    }

    void setLowPass (float freq, float q = 0.7071f)
    {
        active = true;
        freq = std::clamp (freq, 40.0f, static_cast<float> (sr * 0.45));
        const float w0 = juce::MathConstants<float>::twoPi * freq / static_cast<float> (sr);
        const float cosw = std::cos (w0);
        const float alpha = std::sin (w0) / (2.0f * std::max (0.15f, q));
        setNormalized ((1.0f - cosw) * 0.5f, 1.0f - cosw, (1.0f - cosw) * 0.5f,
                       1.0f + alpha, -2.0f * cosw, 1.0f - alpha);
    }

    void setBandPass (float freq, float q = 1.0f)
    {
        active = true;
        freq = std::clamp (freq, 30.0f, static_cast<float> (sr * 0.45));
        const float w0 = juce::MathConstants<float>::twoPi * freq / static_cast<float> (sr);
        const float cosw = std::cos (w0);
        const float alpha = std::sin (w0) / (2.0f * std::max (0.15f, q));
        setNormalized (alpha, 0.0f, -alpha,
                       1.0f + alpha, -2.0f * cosw, 1.0f - alpha);
    }

    void setPeak (float freq, float gainDb, float q = 1.0f)
    {
        if (std::abs (gainDb) < 0.01f) { setBypass(); return; }
        active = true;
        freq = std::clamp (freq, 20.0f, static_cast<float> (sr * 0.45));
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float w0 = juce::MathConstants<float>::twoPi * freq / static_cast<float> (sr);
        const float cosw = std::cos (w0);
        const float alpha = std::sin (w0) / (2.0f * std::max (0.15f, q));
        setNormalized (1.0f + alpha * A, -2.0f * cosw, 1.0f - alpha * A,
                       1.0f + alpha / A, -2.0f * cosw, 1.0f - alpha / A);
    }

    void setLowShelf (float freq, float gainDb)
    {
        if (std::abs (gainDb) < 0.01f) { setBypass(); return; }
        active = true;
        freq = std::clamp (freq, 20.0f, static_cast<float> (sr * 0.45));
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float w0 = juce::MathConstants<float>::twoPi * freq / static_cast<float> (sr);
        const float cosw = std::cos (w0);
        const float sq = std::sqrt (2.0f * A) * std::sin (w0);
        setNormalized (A * ((A + 1.0f) - (A - 1.0f) * cosw + sq),
                       2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosw),
                       A * ((A + 1.0f) - (A - 1.0f) * cosw - sq),
                       (A + 1.0f) + (A - 1.0f) * cosw + sq,
                       -2.0f * ((A - 1.0f) + (A + 1.0f) * cosw),
                       (A + 1.0f) + (A - 1.0f) * cosw - sq);
    }

    void setHighShelf (float freq, float gainDb)
    {
        if (std::abs (gainDb) < 0.01f) { setBypass(); return; }
        active = true;
        freq = std::clamp (freq, 20.0f, static_cast<float> (sr * 0.45));
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float w0 = juce::MathConstants<float>::twoPi * freq / static_cast<float> (sr);
        const float cosw = std::cos (w0);
        const float sq = std::sqrt (2.0f * A) * std::sin (w0);
        setNormalized (A * ((A + 1.0f) + (A - 1.0f) * cosw + sq),
                       -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosw),
                       A * ((A + 1.0f) + (A - 1.0f) * cosw - sq),
                       (A + 1.0f) - (A - 1.0f) * cosw + sq,
                       2.0f * ((A - 1.0f) - (A + 1.0f) * cosw),
                       (A + 1.0f) - (A - 1.0f) * cosw - sq);
    }

    inline float processSample (int ch, float x) noexcept
    {
        if (! active) return x;
        const auto c = static_cast<size_t> (ch & 1);
        const float y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }

    inline void processStereoBlock (float* L, float* R, int numSamples) noexcept
    {
        if (! active) return;
        const float lb0 = b0, lb1 = b1, lb2 = b2, la1 = a1, la2 = a2;
        float z1L = z1[0], z2L = z2[0];
        float z1R = z1[1], z2R = z2[1];

        for (int i = 0; i < numSamples; ++i)
        {
            const float xL = L[i];
            const float yL = lb0 * xL + z1L;
            z1L = lb1 * xL - la1 * yL + z2L;
            z2L = lb2 * xL - la2 * yL;
            L[i] = yL;

            const float xR = R[i];
            const float yR = lb0 * xR + z1R;
            z1R = lb1 * xR - la1 * yR + z2R;
            z2R = lb2 * xR - la2 * yR;
            R[i] = yR;
        }

        z1[0] = z1L; z2[0] = z2L;
        z1[1] = z1R; z2[1] = z2R;
    }

private:
    void setNormalized (float nb0, float nb1, float nb2, float na0, float na1, float na2)
    {
        const float inv = 1.0f / na0;
        b0 = nb0 * inv; b1 = nb1 * inv; b2 = nb2 * inv;
        a1 = na1 * inv; a2 = na2 * inv;
    }

    double sr = 44100.0;
    bool active = false;
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    std::array<float, 2> z1 { 0.0f, 0.0f };
    std::array<float, 2> z2 { 0.0f, 0.0f };
};

//==============================================================================
// Filtro TPT State Variable Filter (Zero-Delay Feedback — resonancia synth)
//==============================================================================
class TptSvfStereo
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        reset();
    }

    void reset()
    {
        ic1eq = { 0.0f, 0.0f };
        ic2eq = { 0.0f, 0.0f };
    }

    bool isActive() const noexcept { return active; }
    void setBypass() { active = false; }

    void setHighPass (float freq, float q = 0.7071f)
    {
        active = true;
        freq = std::clamp (freq, 18.0f, static_cast<float> (sr * 0.44));
        const float g = std::tan (juce::MathConstants<float>::pi * freq / static_cast<float> (sr));
        const float k = 1.0f / std::max (0.25f, q);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = 1.0f; m1 = -k; m2 = -1.0f;
    }

    void setLowPass (float freq, float q = 0.7071f)
    {
        active = true;
        freq = std::clamp (freq, 40.0f, static_cast<float> (sr * 0.44));
        const float g = std::tan (juce::MathConstants<float>::pi * freq / static_cast<float> (sr));
        const float k = 1.0f / std::max (0.25f, q);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = 0.0f; m1 = 0.0f; m2 = 1.0f;
    }

    void setBell (float freq, float gainDb, float q = 1.0f)
    {
        if (std::abs (gainDb) < 0.01f) { setBypass(); return; }
        active = true;
        freq = std::clamp (freq, 20.0f, static_cast<float> (sr * 0.44));
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float g = std::tan (juce::MathConstants<float>::pi * freq / static_cast<float> (sr));
        const float k = 1.0f / (std::max (0.20f, q) * A);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = 1.0f; m1 = k * (A * A - 1.0f); m2 = 0.0f;
    }

    void setLowShelf (float freq, float gainDb, float q = 0.7071f)
    {
        if (std::abs (gainDb) < 0.01f) { setBypass(); return; }
        active = true;
        freq = std::clamp (freq, 20.0f, static_cast<float> (sr * 0.44));
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float g = std::tan (juce::MathConstants<float>::pi * freq / static_cast<float> (sr)) / std::sqrt (A);
        const float k = 1.0f / std::max (0.25f, q);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = 1.0f; m1 = k * (A - 1.0f); m2 = (A * A - 1.0f);
    }

    void setHighShelf (float freq, float gainDb, float q = 0.7071f)
    {
        if (std::abs (gainDb) < 0.01f) { setBypass(); return; }
        active = true;
        freq = std::clamp (freq, 20.0f, static_cast<float> (sr * 0.44));
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float g = std::tan (juce::MathConstants<float>::pi * freq / static_cast<float> (sr)) * std::sqrt (A);
        const float k = 1.0f / std::max (0.25f, q);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = A * A; m1 = k * (1.0f - A) * A; m2 = (1.0f - A * A);
    }

    inline void processStereoBlock (float* L, float* R, int numSamples) noexcept
    {
        if (! active) return;

        const float la1 = a1, la2 = a2, la3 = a3;
        const float lm0 = m0, lm1 = m1, lm2 = m2;
        float ic1L = ic1eq[0], ic2L = ic2eq[0];
        float ic1R = ic1eq[1], ic2R = ic2eq[1];

        for (int i = 0; i < numSamples; ++i)
        {
            const float v0L = L[i];
            const float v3L = v0L - ic2L;
            const float v1L = la1 * ic1L + la2 * v3L;
            const float v2L = ic2L + la2 * ic1L + la3 * v3L;
            ic1L = 2.0f * v1L - ic1L;
            ic2L = 2.0f * v2L - ic2L;
            L[i] = lm0 * v0L + lm1 * v1L + lm2 * v2L;

            const float v0R = R[i];
            const float v3R = v0R - ic2R;
            const float v1R = la1 * ic1R + la2 * v3R;
            const float v2R = ic2R + la2 * ic1R + la3 * v3R;
            ic1R = 2.0f * v1R - ic1R;
            ic2R = 2.0f * v2R - ic2R;
            R[i] = lm0 * v0R + lm1 * v1R + lm2 * v2R;
        }

        ic1eq[0] = ic1L; ic2eq[0] = ic2L;
        ic1eq[1] = ic1R; ic2eq[1] = ic2R;
    }

    inline void processMonoBlock (float* M, int numSamples) noexcept
    {
        if (! active || numSamples <= 0) return;

        const float la1 = a1, la2 = a2, la3 = a3;
        const float lm0 = m0, lm1 = m1, lm2 = m2;
        float ic1 = ic1eq[0], ic2 = ic2eq[0];

        for (int i = 0; i < numSamples; ++i)
        {
            const float v0 = M[i];
            const float v3 = v0 - ic2;
            const float v1 = la1 * ic1 + la2 * v3;
            const float v2 = ic2 + la2 * ic1 + la3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            M[i] = lm0 * v0 + lm1 * v1 + lm2 * v2;
        }

        ic1eq[0] = ic1; ic2eq[0] = ic2;
    }

private:
    double sr = 44100.0;
    bool active = false;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    std::array<float, 2> ic1eq { 0.0f, 0.0f };
    std::array<float, 2> ic2eq { 0.0f, 0.0f };
};

//==============================================================================
// Crossover Linkwitz-Riley 3 Bandas Estereo (Suma plana: low - mid + high)
//==============================================================================
class LR2SplitStereo
{
public:
    void prepare (double sampleRate, float cutoffHz)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fc = std::clamp (cutoffHz, 25.0f, static_cast<float> (sr * 0.42));
        const float k = std::tan (juce::MathConstants<float>::pi * fc / static_cast<float> (sr));
        const float inv = 1.0f / (1.0f + k);
        lpB0 = k * inv;
        hpB0 = inv;
        a1   = (k - 1.0f) * inv;
        reset();
    }

    void reset()
    {
        lp1X.fill (0.0f); lp1Y.fill (0.0f); lp2X.fill (0.0f); lp2Y.fill (0.0f);
        hp1X.fill (0.0f); hp1Y.fill (0.0f); hp2X.fill (0.0f); hp2Y.fill (0.0f);
    }

    inline void processSample (int ch, float x, float& lowOut, float& highOut) noexcept
    {
        const auto c = static_cast<size_t> (ch & 1);
        const float l1 = lpB0 * (x + lp1X[c]) - a1 * lp1Y[c];
        lp1X[c] = x; lp1Y[c] = l1;
        const float l2 = lpB0 * (l1 + lp2X[c]) - a1 * lp2Y[c];
        lp2X[c] = l1; lp2Y[c] = l2;
        lowOut = l2;

        const float h1 = hpB0 * (x - hp1X[c]) - a1 * hp1Y[c];
        hp1X[c] = x; hp1Y[c] = h1;
        const float h2 = hpB0 * (h1 - hp2X[c]) - a1 * hp2Y[c];
        hp2X[c] = h1; hp2Y[c] = h2;
        highOut = h2;
    }

private:
    float lpB0 = 0.05f, hpB0 = 0.95f, a1 = -0.9f;
    std::array<float, 2> lp1X {}, lp1Y {}, lp2X {}, lp2Y {};
    std::array<float, 2> hp1X {}, hp1Y {}, hp2X {}, hp2Y {};
};

class LR2ThreeBandStereo
{
public:
    void prepare (double sampleRate, float lowMidHz = 180.0f, float midHighHz = 2400.0f)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        splitLow.prepare (sr, lowMidHz);
        splitHigh.prepare (sr, midHighHz);

        const float fc = std::clamp (midHighHz, 40.0f, static_cast<float> (sr * 0.42));
        const float k = std::tan (juce::MathConstants<float>::pi * fc / static_cast<float> (sr));
        apCoeff = (k - 1.0f) / (k + 1.0f);
        reset();
    }

    void reset()
    {
        splitLow.reset();
        splitHigh.reset();
        apZ1.fill (0.0f);
    }

    inline void processSample (int ch, float x, float& low, float& mid, float& high) noexcept
    {
        const auto c = static_cast<size_t> (ch & 1);
        float rawLow = 0.0f, midHigh = 0.0f;
        splitLow.processSample (ch, x, rawLow, midHigh);

        const float lowAligned = apCoeff * rawLow + apZ1[c];
        apZ1[c] = rawLow - apCoeff * lowAligned;
        low = lowAligned;

        splitHigh.processSample (ch, midHigh, mid, high);
    }

private:
    LR2SplitStereo splitLow, splitHigh;
    float apCoeff = 0.0f;
    std::array<float, 2> apZ1 { 0.0f, 0.0f };
};

//==============================================================================
// Rack Izquierdo: CyberFxStage v1.1 (Bitcrush / SRR + VHS Dark Warble Musical)
// - Curva responsiva desde 0.12 para Bitcrush y Warble 100% wet (sin comb-filter)
// - Memoria ajustada al milimetro (~32 KB total, 100% L1-friendly)
//==============================================================================
class CyberFxStage
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);

        const size_t needed = std::max<size_t> (128, static_cast<size_t> (sr * 0.042) + 16);
        bufSize = 1;
        while (bufSize < needed) bufSize <<= 1;
        mask = bufSize - 1;
        ringStorage.assign (bufSize * 2, 0.0f);
        writePos = 0;

        postSmoothLpf.prepare (sr);
        postSmoothLpf.setLowPass (11500.0f, 0.7071f);

        smoothCoeff = 1.0f - std::exp (-1.0f / (0.022f * fs));
        lfoInc1L    = juce::MathConstants<float>::twoPi * 0.58f / fs;
        lfoInc1R    = juce::MathConstants<float>::twoPi * 0.69f / fs;
        lfoInc2L    = juce::MathConstants<float>::twoPi * 4.60f / fs;
        lfoInc2R    = juce::MathConstants<float>::twoPi * 5.30f / fs;
        baseDelay   = 0.0145f * fs;
        fsOver1450  = fs / 1450.0f;

        wasActive = false;
        reset();
    }

    void reset()
    {
        std::fill (ringStorage.begin(), ringStorage.end(), 0.0f);
        writePos = 0;
        postSmoothLpf.reset();
        ph1L = 0.0f; ph1R = 1.57f;
        ph2L = 0.7f; ph2R = 2.90f;
        holdL = holdR = 0.0f;
        srrCounter = 0.0f;
        smCrush = smWarble = 0.0f;
        smInit = false;
    }

    void processBuffer (juce::AudioBuffer<float>& buffer, bool enabled,
                        float bitcrushAmt, float warbleAmt) noexcept
    {
        const float tCrush  = std::clamp (bitcrushAmt, 0.0f, 1.0f);
        const float tWarble = std::clamp (warbleAmt,   0.0f, 1.0f);

        if (! enabled || (tCrush <= 0.002f && tWarble <= 0.002f) || buffer.getNumChannels() < 2)
        {
            if (wasActive)
            {
                reset();
                wasActive = false;
            }
            return;
        }
        wasActive = true;

        const int numSamples = buffer.getNumSamples();
        auto* L = buffer.getWritePointer (0);
        auto* R = buffer.getWritePointer (1);

        if (! smInit)
        {
            smCrush  = tCrush;
            smWarble = tWarble;
            smInit   = true;
        }

        const float fs = static_cast<float> (sr);
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        const bool doWarble = (tWarble > 0.002f || smWarble > 0.002f);
        const bool doCrush  = (tCrush  > 0.002f || smCrush  > 0.002f);

        const bool fxMoving = (std::abs (tCrush - smCrush) > 1.0e-4f)
                           || (std::abs (tWarble - smWarble) > 1.0e-4f);
        if (! fxMoving)
        {
            smCrush  = tCrush;
            smWarble = tWarble;
        }

        float* bufL = ringStorage.data();
        float* bufR = bufL + bufSize;
        const size_t lMask = mask;
        size_t wp = writePos;

        for (int i = 0; i < numSamples; ++i)
        {
            if (fxMoving)
            {
                smCrush  += smoothCoeff * (tCrush  - smCrush);
                smWarble += smoothCoeff * (tWarble - smWarble);
            }

            float xL = L[i];
            float xR = R[i];

            // 1. VHS / Cyber Tape Warble (100% wet pitch drift sin comb-filtering!)
            if (doWarble)
            {
                ph1L += lfoInc1L; if (ph1L >= twoPi) ph1L -= twoPi;
                ph1R += lfoInc1R; if (ph1R >= twoPi) ph1R -= twoPi;
                ph2L += lfoInc2L; if (ph2L >= twoPi) ph2L -= twoPi;
                ph2R += lfoInc2R; if (ph2R >= twoPi) ph2R -= twoPi;

                bufL[wp] = xL;
                bufR[wp] = xR;

                // Wow profundo + flutter VHS claramente audible desde 0.15
                const float wDepth = (smWarble * 0.0022f + smWarble * smWarble * 0.0078f) * fs;
                const float modL = (0.68f * CyberDspFast::fastSin (ph1L) + 0.32f * CyberDspFast::fastSin (ph2L)) * wDepth;
                const float modR = (0.68f * CyberDspFast::fastSin (ph1R) + 0.32f * CyberDspFast::fastSin (ph2R)) * wDepth;

                const float wL = readFrac (bufL, wp, lMask, baseDelay + modL);
                const float wR = readFrac (bufR, wp, lMask, baseDelay + modR);

                // Crossfade ultracorto (0..0.06) y luego 100% wet para pitch wobble real
                const float mixW = std::clamp (smWarble * 16.0f, 0.0f, 1.0f);
                xL = xL + (wL - xL) * mixW;
                xR = xR + (wR - xR) * mixW;
                wp = (wp + 1) & lMask;
            }

            // 2. Bitcrush & Sample-Rate Reduction (audible y musical desde 0.12)
            if (doCrush)
            {
                const float cCurve = smCrush * std::sqrt (std::max (0.0001f, smCrush));
                const float stepSamps = 1.0f + (0.18f * smCrush + 0.82f * cCurve) * fsOver1450;
                srrCounter += 1.0f;
                if (srrCounter >= stepSamps)
                {
                    srrCounter -= stepSamps;
                    if (srrCounter >= stepSamps) srrCounter = 0.0f;

                    const float bits = juce::jmap (smCrush, 0.0f, 1.0f, 10.5f, 3.2f);
                    const float levels = CyberDspFast::fastExp2 (bits) * 0.5f;
                    const float invLevels = 1.0f / std::max (2.0f, levels);

                    holdL = std::round (std::clamp (xL, -1.5f, 1.5f) * levels) * invLevels;
                    holdR = std::round (std::clamp (xR, -1.5f, 1.5f) * levels) * invLevels;
                }

                // Alcanza 100% wet en ~0.45 para impacto real sobre CORE y bus
                const float crushBlend = std::clamp (smCrush * 2.25f, 0.0f, 1.0f);
                const float cL = postSmoothLpf.processSample (0, holdL);
                const float cR = postSmoothLpf.processSample (1, holdR);
                xL = xL + (cL - xL) * crushBlend;
                xR = xR + (cR - xR) * crushBlend;
            }

            L[i] = xL;
            R[i] = xR;
        }

        writePos = wp;
    }

private:
    inline float readFrac (const float* buf, size_t wp, size_t lMask, float delaySamples) const noexcept
    {
        const float d = std::clamp (delaySamples, 1.0f, static_cast<float> (bufSize - 4));
        const auto dInt = static_cast<size_t> (d);
        const float frac = d - static_cast<float> (dInt);
        const size_t idx0 = (wp - dInt) & lMask;
        const size_t idx1 = (idx0 - 1) & lMask;
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    double sr = 44100.0;
    size_t bufSize = 4096, mask = 4095, writePos = 0;
    std::vector<float> ringStorage;
    StereoBiquad postSmoothLpf;

    float smoothCoeff = 0.001f;
    float lfoInc1L = 0.0001f, lfoInc1R = 0.0001f, lfoInc2L = 0.0005f, lfoInc2R = 0.0005f;
    float ph1L = 0.0f, ph1R = 1.57f, ph2L = 0.7f, ph2R = 2.90f;
    float baseDelay = 640.0f, fsOver1450 = 33.1f;
    float holdL = 0.0f, holdR = 0.0f, srrCounter = 0.0f;
    float smCrush = 0.0f, smWarble = 0.0f;
    bool smInit = false, wasActive = false;
};

//==============================================================================
// CyberDriveNonlinear v1.1 (2x HQ en MIXING / 1x en TRACKING — 0 aliasing)
// 0: Wavefolder (Cyber Synth) | 1: Industrial Fuzz | 2: Dark VHS Tape (Redisenado!)
//==============================================================================
class CyberDriveStage
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 88200.0;
        const float fs = static_cast<float> (sr);
        dcCoeff     = std::exp (-juce::MathConstants<float>::twoPi * 6.0f   / fs);
        headBumpC   = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 115.0f / fs);
        tapeAtkC    = 1.0f - std::exp (-1.0f / (0.0035f * fs));
        tapeRelC    = 1.0f - std::exp (-1.0f / (0.0550f * fs));
        reset();
    }

    void reset()
    {
        dcIn.fill (0.0f);
        dcOut.fill (0.0f);
        hiLp.fill (0.0f);
        lowBump.fill (0.0f);
        tapeEnv.fill (0.0f);
    }

    void processStereoBlock (float* L, float* R, size_t numSamples, int driveMode, float amount) noexcept
    {
        const float a = std::clamp (amount, 0.0f, 1.0f);
        if (a <= 0.003f || numSamples == 0) return;

        float* ptrs[2] { L, R };
        const float lDcC = dcCoeff;
        const float gc   = std::sqrt (a);

        if (driveMode == 0) // WAVEFOLDER (harmonicos cyberpunk brillantes)
        {
            const float gain  = 1.0f + a * 3.8f;
            const float blend = std::clamp (a * 1.20f, 0.0f, 0.88f);
            const float norm  = 1.0f / (1.0f + a * 0.45f);

            for (size_t c = 0; c < 2; ++c)
            {
                float* data = ptrs[c];
                float lDcIn = dcIn[c], lDcOut = dcOut[c];
                for (size_t i = 0; i < numSamples; ++i)
                {
                    const float x = data[i];
                    const float folded = CyberDspFast::softWavefold (x * gain) * norm;
                    const float y = x * (1.0f - blend) + folded * blend;
                    const float dc = y - lDcIn + lDcC * lDcOut;
                    lDcIn = y; lDcOut = dc;
                    data[i] = dc;
                }
                dcIn[c] = lDcIn; dcOut[c] = lDcOut;
            }
        }
        else if (driveMode == 1) // INDUSTRIAL FUZZ (saturacion asimetrica con cuerpo)
        {
            const float pre = 1.0f + gc * 5.4f;
            const float bias = 0.25f * gc;
            const float bt = CyberDspFast::fastTanh (bias);
            const float invNorm = 1.0f / (1.0f + gc * 1.75f);

            for (size_t c = 0; c < 2; ++c)
            {
                float* data = ptrs[c];
                float lDcIn = dcIn[c], lDcOut = dcOut[c];
                for (size_t i = 0; i < numSamples; ++i)
                {
                    const float x = data[i];
                    const float y = (CyberDspFast::fastTanh (x * pre + bias) - bt) * invNorm;
                    const float dc = y - lDcIn + lDcC * lDcOut;
                    lDcIn = y; lDcOut = dc;
                    data[i] = dc;
                }
                dcIn[c] = lDcIn; dcOut[c] = lDcOut;
            }
        }
        else // 2: DARK VHS TAPE (calibrado a nivel de mezcla: head bump + rolloff dinamico 14k->4.15k + compresion de cinta)
        {
            const float fs = static_cast<float> (sr);
            const float cutoffHz = 14000.0f * CyberDspFast::fastExp2 (-1.75f * a); // 14 kHz -> 4.15 kHz
            const float lpCoeff  = std::clamp (1.0f - std::exp (-juce::MathConstants<float>::twoPi * cutoffHz / fs), 0.02f, 0.99f);
            const float bumpAmt  = 0.36f * a;
            const float preDrive = 1.0f + a * 5.2f;
            const float bias     = 0.24f * gc;
            const float bt       = CyberDspFast::fastTanh (bias);
            const float outNorm  = 1.0f / (1.0f + a * 2.45f);
            const float compAmt  = 0.85f * a;
            const float lBumpC   = headBumpC;
            const float lAtk     = tapeAtkC, lRel = tapeRelC;

            for (size_t c = 0; c < 2; ++c)
            {
                float* data = ptrs[c];
                float lDcIn = dcIn[c], lDcOut = dcOut[c];
                float lHi = hiLp[c], lLow = lowBump[c], lEnv = tapeEnv[c];

                for (size_t i = 0; i < numSamples; ++i)
                {
                    const float x = data[i];

                    // Head bump calido en graves (~115 Hz) + oscurecimiento VHS progresivo
                    lLow += lBumpC * (x - lLow);
                    const float warmed = x + lLow * bumpAmt;
                    lHi  += lpCoeff * (warmed - lHi);

                    // Compresion magnetica suave de cinta + saturacion asimetrica audible a -18 dBFS
                    const float absH = std::abs (lHi);
                    lEnv += ((absH > lEnv) ? lAtk : lRel) * (absH - lEnv);
                    const float tapeComp = 1.0f / (1.0f + lEnv * compAmt);

                    const float sat = (CyberDspFast::fastTanh (lHi * preDrive * tapeComp + bias) - bt) * outNorm;
                    const float dc  = sat - lDcIn + lDcC * lDcOut;
                    lDcIn = sat; lDcOut = dc;
                    data[i] = dc;
                }

                dcIn[c] = lDcIn; dcOut[c] = lDcOut;
                hiLp[c] = lHi; lowBump[c] = lLow; tapeEnv[c] = lEnv;
            }
        }
    }

private:
    double sr = 88200.0;
    float dcCoeff = 0.9996f, headBumpC = 0.008f, tapeAtkC = 0.004f, tapeRelC = 0.0002f;
    std::array<float, 2> dcIn {}, dcOut {}, hiLp {}, lowBump {}, tapeEnv {};
};

//==============================================================================
// Rack Abajo Izquierda: LoFiGraphicEQ (6 Bandas Neon + HPF/LPF Resonantes)
// + 4 Motores Lo-Fi "Under the Hood":
//   0: Clean 2077 | 1: Cassette | 2: 12-Bit DAC | 3: Broken Radio
//==============================================================================
class LoFiGraphicEqLinear
{
public:
    static constexpr int NumBands = 6;
    static constexpr std::array<float, NumBands> BandFreqs { 60.0f, 220.0f, 750.0f, 2000.0f, 5000.0f, 12000.0f };

    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        hpf.prepare (sr);
        radioFocus.prepare (sr);
        for (auto& b : bands) b.prepare (sr);
        reset();
    }

    void reset()
    {
        hpf.reset();
        radioFocus.reset();
        for (auto& b : bands) b.reset();
    }

    void updateParameters (int eqMode, float hpfHz, const std::array<float, NumBands>& bandDb)
    {
        currentMode = std::clamp (eqMode, 0, 3);

        // Resonancia adaptada al caracter Lo-Fi
        float filterQ = 0.78f;
        if (currentMode == 1)      filterQ = 0.92f; // Cassette bump suave
        else if (currentMode == 2) filterQ = 1.15f; // 12-Bit DAC resonante
        else if (currentMode == 3) filterQ = 1.75f; // Broken Radio agresivo

        if (hpfHz > 22.0f) hpf.setHighPass (hpfHz, filterQ);
        else               hpf.setBypass();

        if (currentMode == 3) // Broken Radio: realce nasal sutil de parlante pequeno
            radioFocus.setBell (1450.0f, 2.4f, 1.35f);
        else if (currentMode == 1) // Cassette: micro calidez en graves bajos
            radioFocus.setLowShelf (95.0f, 0.9f, 0.70f);
        else
            radioFocus.setBypass();

        // Bandas 1..5 (60 Hz .. 5 kHz) corren a 1x; Banda 6 (12 kHz) corre en 2x HQ sin cramping de Nyquist
        const float qMid = (currentMode == 0) ? 1.35f : ((currentMode == 3) ? 1.70f : 1.15f);
        bands[0].setLowShelf  (BandFreqs[0], bandDb[0], 0.72f);
        bands[1].setBell      (BandFreqs[1], bandDb[1], qMid);
        bands[2].setBell      (BandFreqs[2], bandDb[2], qMid);
        bands[3].setBell      (BandFreqs[3], bandDb[3], qMid);
        bands[4].setBell      (BandFreqs[4], bandDb[4], qMid);
        bands[5].setBypass();

        // Calcula intensidad del color Lo-Fi "under the hood" segun los faders empujados
        float boostEnergy = 0.0f;
        for (int i = 0; i < NumBands; ++i)
            boostEnergy += std::max (0.0f, bandDb[static_cast<size_t> (i)]);
        const float midHighBoost = std::max (0.0f, bandDb[2]) + std::max (0.0f, bandDb[3]) + std::max (0.0f, bandDb[4]);

        if (currentMode == 0)
            lofiDrive = 0.0f;
        else if (currentMode == 1) // Cassette siempre aporta un piso calido + crece con faders
            lofiDrive = std::clamp (0.18f + boostEnergy * 0.014f, 0.0f, 0.65f);
        else if (currentMode == 2) // 12-Bit DAC crece al empujar medios/agudos
            lofiDrive = std::clamp (0.22f + midHighBoost * 0.022f, 0.0f, 0.78f);
        else // Broken Radio: saturacion de parlante presente
            lofiDrive = std::clamp (0.34f + boostEnergy * 0.018f, 0.0f, 0.88f);
    }

    int getMode() const noexcept       { return currentMode; }
    float getLofiDrive() const noexcept{ return lofiDrive; }

    inline void processStereoBlock (float* L, float* R, int numSamples) noexcept
    {
        hpf.processStereoBlock        (L, R, numSamples);
        radioFocus.processStereoBlock (L, R, numSamples);
        for (size_t i = 0; i < 5; ++i)
            bands[i].processStereoBlock (L, R, numSamples);
    }

private:
    double sr = 44100.0;
    int currentMode = 0;
    float lofiDrive = 0.0f;
    TptSvfStereo hpf, radioFocus;
    std::array<TptSvfStereo, NumBands> bands;
};

// Banda aguda de 12 kHz del Lo-Fi Graphic EQ corriendo dentro del bloque 2x HQ
// Elimina el cramping de Nyquist en 44.1/48 kHz sin agregar latencia adicional
class LoFiEqHighStage
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 88200.0;
        highShelf.prepare (sr);
        reset();
    }

    void reset()
    {
        highShelf.reset();
    }

    void updateParameters (int eqMode, float highDb)
    {
        const int mode = std::clamp (eqMode, 0, 3);
        const float effDb = (mode == 1) ? (highDb * 0.85f) : highDb;
        highShelf.setHighShelf (12000.0f, effDb, 0.70f);
        anyActive = highShelf.isActive();
    }

    bool isActive() const noexcept { return anyActive; }

    inline void processStereoBlock (float* L, float* R, int numSamples) noexcept
    {
        if (! anyActive) return;
        highShelf.processStereoBlock (L, R, numSamples);
    }

private:
    double sr = 88200.0;
    bool anyActive = false;
    TptSvfStereo highShelf;
};

// Etapa no-lineal Lo-Fi del EQ Grafico (corre a 2x HQ para 0 aliasing!)
class LoFiEqColorStage
{
public:
    void prepare (double sampleRate)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 88200.0;
        const float fs = static_cast<float> (sr);
        subSplitCoeff = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 210.0f  / fs);
        hiSplitCoeff  = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 4800.0f / fs);
        dcCoeff       = std::exp (-juce::MathConstants<float>::twoPi * 6.0f / fs);
        reset();
    }

    void reset()
    {
        subState.fill (0.0f);
        hiState.fill (0.0f);
        dcIn.fill (0.0f);
        dcOut.fill (0.0f);
    }

    void processStereoBlock (float* L, float* R, size_t numSamples, int eqMode, float drive) noexcept
    {
        if (eqMode == 0 || drive <= 0.002f || numSamples == 0) return;

        float* ptrs[2] { L, R };
        const float lSub = subSplitCoeff;
        const float lHi  = hiSplitCoeff;
        const float lDcC = dcCoeff;

        if (eqMode == 1) // CASSETTE: saturacion de cinta calida + suavizado de 12k
        {
            const float g = 1.0f + drive * 1.65f;
            const float bias = 0.09f * drive;
            const float bt = CyberDspFast::fastTanh (bias);
            const float invScale = 1.0f / (g * std::max (0.3f, 1.0f - bt * bt));
            const float hiSoft = 0.22f * drive;

            for (size_t c = 0; c < 2; ++c)
            {
                float* data = ptrs[c];
                float sHi = hiState[c], lDcIn = dcIn[c], lDcOut = dcOut[c];
                for (size_t i = 0; i < numSamples; ++i)
                {
                    const float x = data[i];
                    sHi += lHi * (x - sHi);
                    const float xSoft = x - (x - sHi) * hiSoft;
                    const float y = (CyberDspFast::fastTanh (xSoft * g + bias) - bt) * invScale;
                    const float dc = y - lDcIn + lDcC * lDcOut;
                    lDcIn = y; lDcOut = dc;
                    data[i] = dc;
                }
                hiState[c] = sHi; dcIn[c] = lDcIn; dcOut[c] = lDcOut;
            }
        }
        else if (eqMode == 2) // 12-BIT DAC: graves limpios (<210Hz) + textura SP-1200 en medios/agudos
        {
            const float levels = juce::jmap (drive, 0.0f, 1.0f, 140.0f, 28.0f);
            const float invLevels = 1.0f / levels;
            const float gritMix = 0.42f * drive;

            for (size_t c = 0; c < 2; ++c)
            {
                float* data = ptrs[c];
                float sSub = subState[c], lDcIn = dcIn[c], lDcOut = dcOut[c];
                for (size_t i = 0; i < numSamples; ++i)
                {
                    const float x = data[i];
                    sSub += lSub * (x - sSub);
                    const float hi = x - sSub;
                    const float qHi = std::round (std::clamp (hi, -1.5f, 1.5f) * levels) * invLevels;
                    const float y = sSub + hi + (qHi - hi) * gritMix;
                    const float dc = y - lDcIn + lDcC * lDcOut;
                    lDcIn = y; lDcOut = dc;
                    data[i] = dc;
                }
                subState[c] = sSub; dcIn[c] = lDcIn; dcOut[c] = lDcOut;
            }
        }
        else // 3: BROKEN RADIO: micro-saturacion de parlante pequeno
        {
            const float g = 1.0f + drive * 2.8f;
            const float bias = 0.16f * drive;
            const float bt = CyberDspFast::fastTanh (bias);
            const float invNorm = 1.0f / (1.0f + drive * 1.15f);

            for (size_t c = 0; c < 2; ++c)
            {
                float* data = ptrs[c];
                float sSub = subState[c], lDcIn = dcIn[c], lDcOut = dcOut[c];
                for (size_t i = 0; i < numSamples; ++i)
                {
                    const float x = data[i];
                    sSub += lSub * (x - sSub);
                    const float midBand = x - sSub * 0.45f;
                    const float y = (CyberDspFast::fastTanh (midBand * g + bias) - bt) * invNorm;
                    const float dc = y - lDcIn + lDcC * lDcOut;
                    lDcIn = y; lDcOut = dc;
                    data[i] = dc;
                }
                subState[c] = sSub; dcIn[c] = lDcIn; dcOut[c] = lDcOut;
            }
        }
    }

    void processMonoBlock (float* M, size_t numSamples, int eqMode, float drive) noexcept
    {
        if (eqMode == 0 || drive <= 0.002f || numSamples == 0) return;

        const float lSub = subSplitCoeff;
        const float lHi  = hiSplitCoeff;
        const float lDcC = dcCoeff;

        if (eqMode == 1)
        {
            const float g = 1.0f + drive * 1.65f;
            const float bias = 0.09f * drive;
            const float bt = CyberDspFast::fastTanh (bias);
            const float invScale = 1.0f / (g * std::max (0.3f, 1.0f - bt * bt));
            const float hiSoft = 0.22f * drive;
            float sHi = hiState[0], lDcIn = dcIn[0], lDcOut = dcOut[0];
            for (size_t i = 0; i < numSamples; ++i)
            {
                const float x = M[i];
                sHi += lHi * (x - sHi);
                const float xSoft = x - (x - sHi) * hiSoft;
                const float y = (CyberDspFast::fastTanh (xSoft * g + bias) - bt) * invScale;
                const float dc = y - lDcIn + lDcC * lDcOut;
                lDcIn = y; lDcOut = dc;
                M[i] = dc;
            }
            hiState[0] = sHi; dcIn[0] = lDcIn; dcOut[0] = lDcOut;
        }
        else if (eqMode == 2)
        {
            const float levels = juce::jmap (drive, 0.0f, 1.0f, 140.0f, 28.0f);
            const float invLevels = 1.0f / levels;
            const float gritMix = 0.42f * drive;
            float sSub = subState[0], lDcIn = dcIn[0], lDcOut = dcOut[0];
            for (size_t i = 0; i < numSamples; ++i)
            {
                const float x = M[i];
                sSub += lSub * (x - sSub);
                const float hi = x - sSub;
                const float qHi = std::round (std::clamp (hi, -1.5f, 1.5f) * levels) * invLevels;
                const float y = sSub + hi + (qHi - hi) * gritMix;
                const float dc = y - lDcIn + lDcC * lDcOut;
                lDcIn = y; lDcOut = dc;
                M[i] = dc;
            }
            subState[0] = sSub; dcIn[0] = lDcIn; dcOut[0] = lDcOut;
        }
        else
        {
            const float g = 1.0f + drive * 2.8f;
            const float bias = 0.16f * drive;
            const float bt = CyberDspFast::fastTanh (bias);
            const float invNorm = 1.0f / (1.0f + drive * 1.15f);
            float sSub = subState[0], lDcIn = dcIn[0], lDcOut = dcOut[0];
            for (size_t i = 0; i < numSamples; ++i)
            {
                const float x = M[i];
                sSub += lSub * (x - sSub);
                const float midBand = x - sSub * 0.45f;
                const float y = (CyberDspFast::fastTanh (midBand * g + bias) - bt) * invNorm;
                const float dc = y - lDcIn + lDcC * lDcOut;
                lDcIn = y; lDcOut = dc;
                M[i] = dc;
            }
            subState[0] = sSub; dcIn[0] = lDcIn; dcOut[0] = lDcOut;
        }
    }

private:
    float subSplitCoeff = 0.015f, hiSplitCoeff = 0.25f, dcCoeff = 0.9996f;
    std::array<float, 2> subState {}, hiState {}, dcIn {}, dcOut {};
};

//==============================================================================
// CyberStandLoFiEq (EQ Grafico 6 Bandas + HPF/LPF + Lo-Fi Flavor por Atril!)
// Usado en 2:HARM (estereo), 3:FAR L (mono) y 4:FAR R (mono) -> 0.0% CPU en OFF!
//==============================================================================
class CyberStandLoFiEq
{
public:
    static constexpr int NumBands = 6;
    static constexpr std::array<float, NumBands> BandFreqs { 60.0f, 220.0f, 750.0f, 2000.0f, 5000.0f, 12000.0f };

    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        hpf.prepare (sr);
        lpf.prepare (sr);
        radioFocus.prepare (sr);
        for (auto& b : bands) b.prepare (sr);
        colorStage.prepare (sr);
        reset();
    }

    void reset()
    {
        hpf.reset();
        lpf.reset();
        radioFocus.reset();
        for (auto& b : bands) b.reset();
        colorStage.reset();
    }

    void configure (bool eqOn, int eqMode, float hpfHz, float lpfHz,
                    const std::array<float, NumBands>& bandDb)
    {
        if (! eqOn)
        {
            if (active) reset();
            active = false;
            currentMode = 0;
            lofiDrive = 0.0f;
            return;
        }

        currentMode = std::clamp (eqMode, 0, 3);
        float filterQ = 0.78f;
        if (currentMode == 1)      filterQ = 0.92f;
        else if (currentMode == 2) filterQ = 1.15f;
        else if (currentMode == 3) filterQ = 1.75f;

        if (hpfHz > 22.0f) hpf.setHighPass (hpfHz, filterQ);
        else               hpf.setBypass();

        if (lpfHz < 19600.0f) lpf.setLowPass (lpfHz, filterQ);
        else                  lpf.setBypass();

        if (currentMode == 3)      radioFocus.setBell     (1450.0f, 2.4f, 1.35f);
        else if (currentMode == 1) radioFocus.setLowShelf (95.0f,   0.9f, 0.70f);
        else                       radioFocus.setBypass();

        const float qMid = (currentMode == 0) ? 1.35f : ((currentMode == 3) ? 1.70f : 1.15f);
        bands[0].setLowShelf  (BandFreqs[0], bandDb[0], 0.72f);
        bands[1].setBell      (BandFreqs[1], bandDb[1], qMid);
        bands[2].setBell      (BandFreqs[2], bandDb[2], qMid);
        bands[3].setBell      (BandFreqs[3], bandDb[3], qMid);
        bands[4].setBell      (BandFreqs[4], bandDb[4], qMid);
        const float hiDb = (currentMode == 1) ? (bandDb[5] * 0.85f) : bandDb[5];
        bands[5].setHighShelf (BandFreqs[5], hiDb, 0.70f);

        float boostEnergy = 0.0f;
        for (int i = 0; i < NumBands; ++i)
            boostEnergy += std::max (0.0f, bandDb[static_cast<size_t> (i)]);
        const float midHighBoost = std::max (0.0f, bandDb[2]) + std::max (0.0f, bandDb[3]) + std::max (0.0f, bandDb[4]);

        if (currentMode == 0)      lofiDrive = 0.0f;
        else if (currentMode == 1) lofiDrive = std::clamp (0.18f + boostEnergy * 0.014f, 0.0f, 0.65f);
        else if (currentMode == 2) lofiDrive = std::clamp (0.22f + midHighBoost * 0.022f, 0.0f, 0.78f);
        else                       lofiDrive = std::clamp (0.34f + boostEnergy * 0.018f, 0.0f, 0.88f);

        bool anyWork = (currentMode > 0 && lofiDrive > 0.002f)
                    || hpf.isActive() || lpf.isActive() || radioFocus.isActive();
        for (const auto& b : bands)
            if (b.isActive()) { anyWork = true; break; }
        active = anyWork;
    }

    bool isActive() const noexcept { return active; }

    inline void processStereoBlock (float* L, float* R, int numSamples) noexcept
    {
        if (! active || numSamples <= 0) return;
        hpf.processStereoBlock        (L, R, numSamples);
        radioFocus.processStereoBlock (L, R, numSamples);
        for (auto& b : bands)
            b.processStereoBlock (L, R, numSamples);
        if (currentMode > 0 && lofiDrive > 0.002f)
            colorStage.processStereoBlock (L, R, static_cast<size_t> (numSamples), currentMode, lofiDrive);
        lpf.processStereoBlock        (L, R, numSamples);
    }

    inline void processMonoBlock (float* M, int numSamples) noexcept
    {
        if (! active || numSamples <= 0) return;
        hpf.processMonoBlock        (M, numSamples);
        radioFocus.processMonoBlock (M, numSamples);
        for (auto& b : bands)
            b.processMonoBlock (M, numSamples);
        if (currentMode > 0 && lofiDrive > 0.002f)
            colorStage.processMonoBlock (M, static_cast<size_t> (numSamples), currentMode, lofiDrive);
        lpf.processMonoBlock        (M, numSamples);
    }

private:
    double sr = 44100.0;
    bool active = false;
    int currentMode = 0;
    float lofiDrive = 0.0f;
    TptSvfStereo hpf, lpf, radioFocus;
    std::array<TptSvfStereo, NumBands> bands;
    LoFiEqColorStage colorStage;
};

//==============================================================================
// Rack Abajo Centro: CyberDynamicsStage (1x — Bloques + Auto-Gain RMS en OTT)
// 0: OTT Dark (3-Band Up/Down) | 1: VCA Smash (Bus) | 2: Gate / Slicer
//==============================================================================
class CyberDynamicsStage
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        const float fs = static_cast<float> (sr);

        xover.prepare (sr, 180.0f, 2400.0f);
        scHpf.prepare (sr);
        scHpf.setHighPass (115.0f, 0.7071f);

        static constexpr std::array<float, 3> atkMs { 13.0f, 7.5f, 4.8f };
        static constexpr std::array<float, 3> relMs { 155.0f, 100.0f, 92.0f };
        for (size_t b = 0; b < 3; ++b)
        {
            bandAtk[b] = std::exp (-1.0f / (0.001f * atkMs[b] * fs));
            bandRel[b] = std::exp (-1.0f / (0.001f * relMs[b] * fs));
        }

        bandRmsCoeff = 1.0f - std::exp (-1.0f / (0.035f * fs));
        agcRmsCoeff  = 1.0f - std::exp (-1.0f / (0.180f * fs));
        agcSmCoeff   = 1.0f - std::exp (-1.0f / (0.220f * fs));

        vcaAtk     = std::exp (-1.0f / (0.0030f * fs));
        vcaRel     = std::exp (-1.0f / (0.0550f * fs));
        vcaRelSlow = std::exp (-1.0f / (0.2600f * fs));
        gateAtk = 1.0f - std::exp (-1.0f / (0.0012f * fs));
        gateRel = 1.0f - std::exp (-1.0f / (0.0680f * fs));
        gateHoldSamples = std::max (64, static_cast<int> (0.018f * fs));
        parAtk  = std::exp (-1.0f / (0.0004f * fs));
        parRel  = std::exp (-1.0f / (0.0500f * fs));

        reset();
    }

    void reset()
    {
        xover.reset();
        scHpf.reset();
        for (size_t b = 0; b < 3; ++b)
        {
            bandEnv[b].fill (0.0f);
            bandRmsSq[b].fill (0.0f);
        }
        preRmsSq = postRmsSq = autoTrimDb = 0.0f;
        vcaEnv.fill (0.0f);
        vcaSlowEnv.fill (0.0f);
        vcaPreRmsSq = vcaPostRmsSq = vcaAutoTrimDb = 0.0f;
        gateEnv.fill (0.0f);
        gateGain.fill (1.0f);
        gateHoldCount.fill (0);
        gateOpenState.fill (false);
        parEnv = 0.0f;
        gainReductionDb.store (0.0f);
    }

    void configure (int compType, float thresholdDb, bool useScFilter, bool linkStereo)
    {
        const int nextModel = std::clamp (compType, 0, 2);
        if (nextModel != model)
        {
            preRmsSq = postRmsSq = autoTrimDb = 0.0f;
            vcaPreRmsSq = vcaPostRmsSq = vcaAutoTrimDb = 0.0f;
            gateGain.fill (1.0f);
            gateHoldCount.fill (0);
            gateOpenState.fill (false);
        }
        model = nextModel;
        threshDb = std::clamp (thresholdDb, -48.0f, 0.0f);
        scFilterOn = useScFilter;
        stereoLinked = linkStereo;
    }

    void processStereoBlock (float* L, float* R, int numSamples, float wetMix, float& frameMaxGr) noexcept
    {
        if (model == 1)
        {
            processVcaSmashBlock (L, R, numSamples, wetMix, frameMaxGr);
            return;
        }
        if (model == 2)
        {
            processGateSlicerBlock (L, R, numSamples, wetMix, frameMaxGr);
            return;
        }

        // 0: OTT DARK (3-Band Up/Down con Auto-Gain RMS inteligente)
        static constexpr std::array<float, 3> bandTrimDb   {  0.0f, -1.0f, -1.8f };
        static constexpr std::array<float, 3> maxUpBoostDb {  6.8f,  7.5f,  4.8f };
        constexpr float kneeDb = 6.0f;
        const float dryMix = 1.0f - wetMix;
        const bool doLink  = stereoLinked;
        const bool doScFlt = scFilterOn;
        // Rampa suave a 0.00 dB: en THRESHOLD = 0.0 dB (Blank Canvas) OTT Dark queda 100% neutro!
        const float compEngage = std::clamp (-threshDb / 2.5f, 0.0f, 1.0f);
        const float darkHiGain = 1.0f - 0.08f * compEngage;
        float maxGr = frameMaxGr;

        for (int i = 0; i < numSamples; ++i)
        {
            const float inL = L[i];
            const float inR = R[i];

            float lowL = 0.0f, midL = 0.0f, hiL = 0.0f;
            float lowR = 0.0f, midR = 0.0f, hiR = 0.0f;
            xover.processSample (0, inL, lowL, midL, hiL);
            xover.processSample (1, inR, lowR, midR, hiR);

            // Senal DRY alineada en fase con el crossover LR2 (0.00 dB plano en cualquier valor de MIX!)
            const float dryAlignedL = lowL - midL + hiL;
            const float dryAlignedR = lowR - midR + hiR;

            std::array<float, 3> bL { lowL, midL, hiL };
            std::array<float, 3> bR { lowR, midR, hiR };

            float maxBandGr = 0.0f;

            for (size_t b = 0; b < 3; ++b)
            {
                const bool lowProt = (b == 0 && doScFlt);
                const float downThresh = threshDb + bandTrimDb[b] * compEngage + (lowProt ? 4.0f : 0.0f);
                const float upThresh   = downThresh - 10.0f;

                auto calcGainDb = [&] (float level) noexcept -> float
                {
                    const float db = CyberDspFast::fastGainToDb (level + 1.0e-6f);
                    float deltaDb = 0.0f;

                    const float diff = db - downThresh;
                    float over = 0.0f;
                    if (2.0f * diff >= -kneeDb)
                    {
                        if (2.0f * std::abs (diff) <= kneeDb)
                            over = (diff + kneeDb * 0.5f) * (diff + kneeDb * 0.5f) / (2.0f * kneeDb);
                        else
                            over = diff;
                    }
                    if (over > 0.0f)
                    {
                        const float ratio = lowProt ? 2.8f : 4.8f;
                        deltaDb -= over * (1.0f - 1.0f / ratio) * compEngage;
                    }
                    if (! lowProt && compEngage > 0.001f && db < upThresh && db > -56.0f)
                    {
                        const float under = upThresh - db;
                        const float gate  = std::clamp ((db + 56.0f) / 10.0f, 0.0f, 1.0f);
                        deltaDb += std::min (under * 0.44f, maxUpBoostDb[b]) * gate * compEngage;
                    }
                    float makeup = std::clamp ((-downThresh - 8.0f) * 0.36f, 0.0f, 10.0f);
                    if (lowProt) makeup *= 0.60f;
                    return deltaDb + makeup * compEngage;
                };

                if (doLink)
                {
                    const float detPk = std::max (std::abs (bL[b]), std::abs (bR[b]));
                    const float coeff = (detPk > bandEnv[b][0]) ? bandAtk[b] : bandRel[b];
                    bandEnv[b][0] = coeff * bandEnv[b][0] + (1.0f - coeff) * detPk;
                    bandEnv[b][1] = bandEnv[b][0];

                    const float sq = 0.5f * (bL[b] * bL[b] + bR[b] * bR[b]);
                    bandRmsSq[b][0] += bandRmsCoeff * (sq - bandRmsSq[b][0]);
                    bandRmsSq[b][1]  = bandRmsSq[b][0];

                    const float detHyb = 0.55f * std::sqrt (std::max (0.0f, bandRmsSq[b][0])) + 0.45f * bandEnv[b][0];
                    const float gDb    = calcGainDb (detHyb);
                    const float gLin   = CyberDspFast::fastDbToGain (gDb);
                    bL[b] *= gLin;
                    bR[b] *= gLin;
                    if (-gDb > maxBandGr) maxBandGr = -gDb;
                }
                else
                {
                    const float detPkL = std::abs (bL[b]);
                    const float detPkR = std::abs (bR[b]);
                    bandEnv[b][0] = ((detPkL > bandEnv[b][0]) ? bandAtk[b] : bandRel[b]) * bandEnv[b][0]
                                  + (1.0f - ((detPkL > bandEnv[b][0]) ? bandAtk[b] : bandRel[b])) * detPkL;
                    bandEnv[b][1] = ((detPkR > bandEnv[b][1]) ? bandAtk[b] : bandRel[b]) * bandEnv[b][1]
                                  + (1.0f - ((detPkR > bandEnv[b][1]) ? bandAtk[b] : bandRel[b])) * detPkR;

                    bandRmsSq[b][0] += bandRmsCoeff * (bL[b] * bL[b] - bandRmsSq[b][0]);
                    bandRmsSq[b][1] += bandRmsCoeff * (bR[b] * bR[b] - bandRmsSq[b][1]);

                    const float gDbL = calcGainDb (0.55f * std::sqrt (std::max (0.0f, bandRmsSq[b][0])) + 0.45f * bandEnv[b][0]);
                    const float gDbR = calcGainDb (0.55f * std::sqrt (std::max (0.0f, bandRmsSq[b][1])) + 0.45f * bandEnv[b][1]);
                    bL[b] *= CyberDspFast::fastDbToGain (gDbL);
                    bR[b] *= CyberDspFast::fastDbToGain (gDbR);
                    const float gr = std::max (-gDbL, -gDbR);
                    if (gr > maxBandGr) maxBandGr = gr;
                }
            }

            // Recombinacion LR2 + ligero acento dark (-0.7 dB en high band escalado por compEngage)
            float compL = bL[0] - bL[1] + bL[2] * darkHiGain;
            float compR = bR[0] - bR[1] + bR[2] * darkHiGain;

            const float inEnergy   = 0.5f * (dryAlignedL * dryAlignedL + dryAlignedR * dryAlignedR);
            const float postEnergy = 0.5f * (compL * compL + compR * compR);
            preRmsSq  += agcRmsCoeff * (inEnergy   - preRmsSq);
            postRmsSq += agcRmsCoeff * (postEnergy - postRmsSq);

            const float preRms = std::sqrt (std::max (0.0f, preRmsSq));
            if (compEngage <= 0.001f)
            {
                autoTrimDb += agcSmCoeff * (0.0f - autoTrimDb);
            }
            else if (preRms > 0.0063f)
            {
                const float postRms  = std::sqrt (std::max (0.0f, postRmsSq));
                const float ratioDb  = CyberDspFast::fastGainToDb ((preRms + 1.0e-6f) / (postRms + 1.0e-6f)) + 0.4f * compEngage;
                const float wantTrim = std::clamp (ratioDb, -2.5f, 12.5f);
                autoTrimDb += agcSmCoeff * (wantTrim - autoTrimDb);
            }

            const float trimLin = CyberDspFast::fastDbToGain (autoTrimDb);
            L[i] = dryAlignedL * dryMix + (compL * trimLin) * wetMix;
            R[i] = dryAlignedR * dryMix + (compR * trimLin) * wetMix;

            if (maxBandGr > maxGr) maxGr = maxBandGr;
        }
        frameMaxGr = maxGr;
    }

    void processParallelCrushBlock (float* L, float* R, int numSamples, float amount) noexcept
    {
        if (amount <= 0.001f) return;
        float lEnv = parEnv;
        const float lAtk = parAtk, lRel = parRel;

        for (int i = 0; i < numSamples; ++i)
        {
            const float inL = L[i];
            const float inR = R[i];
            const float det = std::max (std::abs (inL), std::abs (inR));
            const float c = (det > lEnv) ? lAtk : lRel;
            lEnv = c * lEnv + (1.0f - c) * det;

            const float db = CyberDspFast::fastGainToDb (lEnv + 1.0e-6f);
            const float over = std::max (0.0f, db - (-24.0f));
            const float grDb = over * (1.0f - 1.0f / 12.0f);
            const float gLin = CyberDspFast::fastDbToGain (-grDb + 6.0f);

            const float pL = CyberDspFast::fastTanh (inL * gLin * 0.94f) / 0.94f;
            const float pR = CyberDspFast::fastTanh (inR * gLin * 0.94f) / 0.94f;
            L[i] = inL + (pL - inL) * amount;
            R[i] = inR + (pR - inR) * amount;
        }
        parEnv = lEnv;
    }

    void publishGr (float maxGr) noexcept { gainReductionDb.store (std::clamp (maxGr, 0.0f, 24.0f), std::memory_order_relaxed); }
    float getGainReductionDb() const { return gainReductionDb.load (std::memory_order_relaxed); }

private:
    void processVcaSmashBlock (float* L, float* R, int numSamples, float wetMix, float& frameMaxGr) noexcept
    {
        constexpr float ratio  = 8.0f;
        constexpr float kneeDb = 3.5f;
        const float dryMix = 1.0f - wetMix;
        const bool doSc    = scFilterOn;
        const bool doLink  = stereoLinked;
        float maxGr = frameMaxGr;

        // Auto-Release dual tipo SSL G-Bus: rapido en transientes (55 ms) + sostenido musical (260 ms)
        auto calcGr = [&] (int ch, float level) noexcept -> float
        {
            const auto c = static_cast<size_t> (ch & 1);
            const float cF = (level > vcaEnv[c])     ? vcaAtk : vcaRel;
            const float cS = (level > vcaSlowEnv[c]) ? vcaAtk : vcaRelSlow;
            vcaEnv[c]     = cF * vcaEnv[c]     + (1.0f - cF) * level;
            vcaSlowEnv[c] = cS * vcaSlowEnv[c] + (1.0f - cS) * level;

            const float effEnv = std::max (vcaEnv[c], vcaSlowEnv[c] * 0.85f);
            const float db = CyberDspFast::fastGainToDb (effEnv + 1.0e-6f);
            const float diff = db - threshDb;
            float over = 0.0f;
            if (2.0f * diff >= -kneeDb)
            {
                if (2.0f * std::abs (diff) <= kneeDb)
                    over = (diff + kneeDb * 0.5f) * (diff + kneeDb * 0.5f) / (2.0f * kneeDb);
                else
                    over = diff;
            }
            return over * (1.0f - 1.0f / ratio);
        };

        for (int i = 0; i < numSamples; ++i)
        {
            const float inL = L[i];
            const float inR = R[i];
            const float detL = doSc ? scHpf.processSample (0, inL) : inL;
            const float detR = doSc ? scHpf.processSample (1, inR) : inR;

            float grL = 0.0f, grR = 0.0f;
            if (doLink)
            {
                grL = grR = calcGr (0, std::max (std::abs (detL), std::abs (detR)));
                vcaEnv[1]     = vcaEnv[0];
                vcaSlowEnv[1] = vcaSlowEnv[0];
            }
            else
            {
                grL = calcGr (0, std::abs (detL));
                grR = calcGr (1, std::abs (detR));
            }

            float cL = inL * CyberDspFast::fastDbToGain (-grL);
            float cR = inR * CyberDspFast::fastDbToGain (-grR);

            // Auto-Gain RMS inteligente (igual que OTT Dark) + pegada armonica de bus
            const float inEnergy   = 0.5f * (inL * inL + inR * inR);
            const float postEnergy = 0.5f * (cL * cL + cR * cR);
            vcaPreRmsSq  += agcRmsCoeff * (inEnergy   - vcaPreRmsSq);
            vcaPostRmsSq += agcRmsCoeff * (postEnergy - vcaPostRmsSq);

            const float preRms = std::sqrt (std::max (0.0f, vcaPreRmsSq));
            if (preRms > 0.005f)
            {
                const float postRms  = std::sqrt (std::max (0.0f, vcaPostRmsSq));
                const float ratioDb  = CyberDspFast::fastGainToDb ((preRms + 1.0e-6f) / (postRms + 1.0e-6f)) + 0.8f;
                const float wantTrim = std::clamp (ratioDb, -1.5f, 18.0f);
                vcaAutoTrimDb += agcSmCoeff * (wantTrim - vcaAutoTrimDb);
            }

            const float trimLin = CyberDspFast::fastDbToGain (vcaAutoTrimDb);
            cL *= trimLin;
            cR *= trimLin;

            const float avgGr = 0.5f * (grL + grR);
            if (avgGr > 2.0f)
            {
                const float glue = 1.0f + std::clamp ((avgGr - 2.0f) * 0.045f, 0.0f, 0.55f);
                cL = CyberDspFast::fastTanh (cL * glue) / glue;
                cR = CyberDspFast::fastTanh (cR * glue) / glue;
            }

            L[i] = inL * dryMix + cL * wetMix;
            R[i] = inR * dryMix + cR * wetMix;

            const float m = std::max (grL, grR);
            if (m > maxGr) maxGr = m;
        }
        frameMaxGr = maxGr;
    }

    void processGateSlicerBlock (float* L, float* R, int numSamples, float wetMix, float& frameMaxGr) noexcept
    {
        // Threshold directo real (-48..0 dB) + histeresis 3.5 dB + hold 18 ms + cierre real (-60 dB)
        const float openThreshLin  = CyberDspFast::fastDbToGain (threshDb);
        const float closeThreshLin = CyberDspFast::fastDbToGain (threshDb - 3.5f);
        const float dryMix = 1.0f - wetMix;
        const bool doSc    = scFilterOn;
        const bool doLink  = stereoLinked;
        const int  holdMax = gateHoldSamples;
        float maxGr = frameMaxGr;

        auto stepGateChannel = [&] (size_t c, float det) noexcept -> float
        {
            gateEnv[c] += ((det > gateEnv[c]) ? gateAtk : gateRel) * (det - gateEnv[c]);
            if (gateEnv[c] >= openThreshLin)
            {
                gateOpenState[c] = true;
                gateHoldCount[c] = holdMax;
            }
            else if (gateOpenState[c])
            {
                if (gateEnv[c] >= closeThreshLin)
                    gateHoldCount[c] = holdMax;
                else if (gateHoldCount[c] > 0)
                    --gateHoldCount[c];
                else
                    gateOpenState[c] = false;
            }

            const float targetG = gateOpenState[c] ? 1.0f : 0.001f;
            gateGain[c] += ((targetG > gateGain[c]) ? gateAtk : gateRel) * (targetG - gateGain[c]);
            return gateGain[c];
        };

        for (int i = 0; i < numSamples; ++i)
        {
            const float inL = L[i];
            const float inR = R[i];
            const float detL = std::abs (doSc ? scHpf.processSample (0, inL) : inL);
            const float detR = std::abs (doSc ? scHpf.processSample (1, inR) : inR);

            float gL = 1.0f, gR = 1.0f;
            if (doLink)
            {
                gL = gR = stepGateChannel (0, std::max (detL, detR));
                gateEnv[1]       = gateEnv[0];
                gateGain[1]      = gateGain[0];
                gateHoldCount[1] = gateHoldCount[0];
                gateOpenState[1] = gateOpenState[0];
            }
            else
            {
                gL = stepGateChannel (0, detL);
                gR = stepGateChannel (1, detR);
            }

            L[i] = inL * (dryMix + gL * wetMix);
            R[i] = inR * (dryMix + gR * wetMix);

            const float minG = std::min (gL, gR);
            const float grDb = std::clamp (-CyberDspFast::fastGainToDb (minG + 1.0e-5f), 0.0f, 24.0f);
            if (grDb > maxGr) maxGr = grDb;
        }
        frameMaxGr = maxGr;
    }

    double sr = 44100.0;
    int model = 0;
    float threshDb = -16.0f;
    bool scFilterOn = false, stereoLinked = true;

    LR2ThreeBandStereo xover;
    StereoBiquad scHpf;
    std::array<float, 3> bandAtk {}, bandRel {};
    std::array<std::array<float, 2>, 3> bandEnv {};
    std::array<std::array<float, 2>, 3> bandRmsSq {};
    float bandRmsCoeff = 0.001f, agcRmsCoeff = 0.0002f, agcSmCoeff = 0.0001f;
    float preRmsSq = 0.0f, postRmsSq = 0.0f, autoTrimDb = 0.0f;

    float vcaAtk = 0.98f, vcaRel = 0.999f, vcaRelSlow = 0.9996f;
    std::array<float, 2> vcaEnv     { 0.0f, 0.0f };
    std::array<float, 2> vcaSlowEnv { 0.0f, 0.0f };
    float vcaPreRmsSq = 0.0f, vcaPostRmsSq = 0.0f, vcaAutoTrimDb = 0.0f;

    float gateAtk = 0.01f, gateRel = 0.001f;
    int gateHoldSamples = 792;
    std::array<float, 2> gateEnv { 0.0f, 0.0f }, gateGain { 1.0f, 1.0f };
    std::array<int, 2>   gateHoldCount { 0, 0 };
    std::array<bool, 2>  gateOpenState { false, false };

    float parAtk = 0.95f, parRel = 0.998f, parEnv = 0.0f;
    std::atomic<float> gainReductionDb { 0.0f };
};

//==============================================================================
// Voicing liviano de Gabinetes, FRFR y Fuentes Experimentales 2077 (0..13)
//  0..2: Vocals / Drums / Synth (flat bypass -> 0% CPU)
//  3: Cyber Monitors | 4-5: Guitar Cab Mono/Stereo | 6: Bass / 808 Sub
//  7: Line / Direct (flat bypass -> 0% CPU)
//  8-9: FRFR Cab Mono/Stereo
//  10: Subway PA | 11: Arcade Cabinet | 12: Walkie-Talkie | 13: Cassette Boombox
//==============================================================================
class CyberSourceVoicing
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        for (int i = 0; i < 4; ++i) filt[static_cast<size_t> (i)].prepare (sr);
        const float t = std::tan (juce::MathConstants<float>::pi * 1800.0f / static_cast<float> (sr));
        monXoverApCoeff = (t - 1.0f) / (t + 1.0f);
        reset();
    }

    void reset()
    {
        for (auto& f : filt) f.reset();
        monApZ1.fill (0.0f);
    }

    void configure (int sourceIdx, float offAxisNorm)
    {
        active = false;
        isMonitorMode = false;
        boomboxCrossfeed = false;
        stereoSpread = 0.0f;
        driverGrit = 0.0f;
        for (auto& f : filt) f.setBypass();

        const float offAx = std::clamp (offAxisNorm, 0.0f, 1.0f);
        if (sourceIdx == 3) // Cyber Monitors (fase de crossover 1.8 kHz + crossfeed estereo)
        {
            active = true;
            isMonitorMode = true;
            filt[0].setHighPass (38.0f, 0.72f);
            filt[1].setPeak     (68.0f, 1.4f, 1.3f);
            filt[2].setPeak     (2900.0f, juce::jmap (offAx, 0.0f, 1.0f, 1.5f, 0.2f), 1.0f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 17500.0f, 11500.0f), 0.72f);
        }
        else if (sourceIdx == 4 || sourceIdx == 5) // Guitar Cab Mono / Stereo
        {
            active = true;
            stereoSpread = (sourceIdx == 5) ? 0.30f : 0.0f;
            filt[0].setHighPass (85.0f, 0.82f);
            filt[1].setPeak     (120.0f, 2.6f, 1.8f);
            filt[2].setPeak     (2300.0f, juce::jmap (offAx, 0.0f, 1.0f, 2.4f, 0.5f), 1.45f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 5900.0f, 3600.0f), 0.82f);
        }
        else if (sourceIdx == 6) // Bass / 808 Sub Rig
        {
            active = true;
            filt[0].setHighPass (30.0f, 0.78f);
            filt[1].setPeak     (62.0f, 2.8f, 1.35f);
            filt[2].setPeak     (760.0f, 2.0f, 1.30f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 4600.0f, 2600.0f), 0.80f);
        }
        else if (sourceIdx == 8 || sourceIdx == 9) // FRFR Cab Mono / Stereo (ideal para NAM / modeladores!)
        {
            active = true;
            stereoSpread = (sourceIdx == 9) ? 0.18f : 0.0f;
            filt[0].setHighPass (52.0f, 0.72f);
            filt[1].setPeak     (95.0f, 1.2f, 1.10f);
            filt[2].setPeak     (3200.0f, juce::jmap (offAx, 0.0f, 1.0f, 0.6f, -1.2f), 0.95f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 16500.0f, 10500.0f), 0.72f);
        }
        else if (sourceIdx == 10) // Subway PA (Bocina metalica de estacion de metro, Mono)
        {
            active = true;
            driverGrit = 0.28f;
            filt[0].setHighPass (440.0f, 0.92f);
            filt[1].setPeak     (1250.0f, 4.2f, 1.35f);
            filt[2].setPeak     (2650.0f, juce::jmap (offAx, 0.0f, 1.0f, 3.0f, 0.4f), 1.60f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 4200.0f, 2700.0f), 0.90f);
        }
        else if (sourceIdx == 11) // Arcade Cabinet (Parlante retro de madera CRT, Mono)
        {
            active = true;
            driverGrit = 0.16f;
            filt[0].setHighPass (195.0f, 0.85f);
            filt[1].setPeak     (340.0f, 2.6f, 1.50f);
            filt[2].setPeak     (2200.0f, juce::jmap (offAx, 0.0f, 1.0f, 2.4f, 0.4f), 1.25f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 6200.0f, 4000.0f), 0.82f);
        }
        else if (sourceIdx == 12) // Walkie-Talkie (Transceptor comm-radio tactico, Mono)
        {
            active = true;
            driverGrit = 0.48f;
            filt[0].setHighPass (620.0f, 1.15f);
            filt[1].setPeak     (1650.0f, 4.8f, 1.55f);
            filt[2].setPeak     (2400.0f, juce::jmap (offAx, 0.0f, 1.0f, 2.0f, -0.5f), 1.80f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 3000.0f, 2100.0f), 1.10f);
        }
        else if (sourceIdx == 13) // Cassette Boombox (Radiograbadora portatil doble parlante, Estereo)
        {
            active = true;
            boomboxCrossfeed = true;
            driverGrit = 0.20f;
            filt[0].setHighPass (92.0f, 0.95f);
            filt[1].setPeak     (128.0f, 2.8f, 1.35f);
            filt[2].setPeak     (3100.0f, juce::jmap (offAx, 0.0f, 1.0f, 1.6f, -0.4f), 1.05f);
            filt[3].setLowPass  (juce::jmap (offAx, 0.0f, 1.0f, 9200.0f, 6000.0f), 0.78f);
        }
    }

    void processBuffer (juce::AudioBuffer<float>& buffer) noexcept
    {
        if (! active || buffer.getNumChannels() < 2) return;
        const int n = buffer.getNumSamples();
        auto* L = buffer.getWritePointer (0);
        auto* R = buffer.getWritePointer (1);

        for (auto& f : filt)
            f.processStereoBlock (L, R, n);

        if (driverGrit > 0.005f)
        {
            const float drive   = 1.0f + driverGrit * 3.6f;
            const float bias    = 0.14f * driverGrit;
            const float bt      = CyberDspFast::fastTanh (bias);
            const float invNorm = 1.0f / (1.0f + driverGrit * 1.45f);
            for (int i = 0; i < n; ++i)
            {
                L[i] = (CyberDspFast::fastTanh (L[i] * drive + bias) - bt) * invNorm;
                R[i] = (CyberDspFast::fastTanh (R[i] * drive + bias) - bt) * invNorm;
            }
        }

        if (isMonitorMode)
        {
            const float c = monXoverApCoeff;
            float zL = monApZ1[0], zR = monApZ1[1];
            for (int i = 0; i < n; ++i)
            {
                const float xL = L[i], xR = R[i];
                const float aL = c * xL + zL; zL = xL - c * aL;
                const float aR = c * xR + zR; zR = xR - c * aR;
                L[i] = aL * 0.86f + aR * 0.14f;
                R[i] = aR * 0.86f + aL * 0.14f;
            }
            monApZ1[0] = zL; monApZ1[1] = zR;
        }
        else if (boomboxCrossfeed)
        {
            for (int i = 0; i < n; ++i)
            {
                const float xL = L[i], xR = R[i];
                L[i] = xL * 0.78f + xR * 0.22f;
                R[i] = xR * 0.78f + xL * 0.22f;
            }
        }
        else if (stereoSpread > 0.001f)
        {
            const float sideMul = 1.0f + stereoSpread;
            for (int i = 0; i < n; ++i)
            {
                const float mid  = 0.5f * (L[i] + R[i]);
                const float side = 0.5f * (L[i] - R[i]) * sideMul;
                L[i] = mid + side;
                R[i] = mid - side;
            }
        }
    }

private:
    double sr = 44100.0;
    bool active = false, isMonitorMode = false, boomboxCrossfeed = false;
    float stereoSpread = 0.0f, driverGrit = 0.0f, monXoverApCoeff = 0.0f;
    std::array<float, 2> monApZ1 { 0.0f, 0.0f };
    std::array<StereoBiquad, 4> filt;
};

//==============================================================================
// CyberConsoleChain (Arquitectura 2x HQ Inteligente — Ultra bajo CPU)
// Solo las etapas no-lineales (CyberDrive + LoFi EQ Color) corren a 2x HQ!
//==============================================================================
class CyberConsoleChain
{
public:
    CyberConsoleChain()
        : oversampling (2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true)
    {}

    void prepare (double baseSampleRate, int maxBlockSize)
    {
        oversampling.initProcessing (static_cast<size_t> (maxBlockSize));
        const double osRate = baseSampleRate * 2.0;

        bypassLatencySamples = std::max (0, static_cast<int> (std::lround (oversampling.getLatencyInSamples())));
        bypassDelayL.assign (static_cast<size_t> (bypassLatencySamples + 1), 0.0f);
        bypassDelayR.assign (static_cast<size_t> (bypassLatencySamples + 1), 0.0f);
        bypassWritePos = 0;

        eqLin1x.prepare (baseSampleRate);
        dyn1x.prepare   (baseSampleRate);

        eqHigh2x.prepare  (osRate);
        eqHigh1x.prepare  (baseSampleRate);
        eqLpf2x.prepare   (osRate);
        eqLpf1x.prepare   (baseSampleRate);
        drive2x.prepare   (osRate);
        drive1x.prepare   (baseSampleRate);
        eqColor2x.prepare (osRate);
        eqColor1x.prepare (baseSampleRate);

        hqInitialized = false;
        wasBypassedHq = false;
        reset();
    }

    void reset()
    {
        oversampling.reset();
        std::fill (bypassDelayL.begin(), bypassDelayL.end(), 0.0f);
        std::fill (bypassDelayR.begin(), bypassDelayR.end(), 0.0f);
        bypassWritePos = 0;
        eqLin1x.reset();
        dyn1x.reset();
        eqHigh2x.reset();  eqHigh1x.reset();
        eqLpf2x.reset();   eqLpf1x.reset();
        drive2x.reset();   drive1x.reset();
        eqColor2x.reset(); eqColor1x.reset();
        activeGrDb.store (0.0f);
    }

    int getOversampledLatencySamples() const
    {
        return std::max (0, static_cast<int> (std::lround (oversampling.getLatencyInSamples())));
    }

    float getMainCompGrDb() const { return activeGrDb.load (std::memory_order_relaxed); }
    void  clearGr() noexcept      { activeGrDb.store (0.0f, std::memory_order_relaxed); }

    void updateEq (int eqMode, float hpfHz, float lpfHz, const std::array<float, 6>& bandDb)
    {
        eqLin1x.updateParameters  (eqMode, hpfHz, bandDb);
        eqHigh2x.updateParameters (eqMode, bandDb[5]);
        eqHigh1x.updateParameters (eqMode, bandDb[5]);
        const int m = std::clamp (eqMode, 0, 3);
        const float filterQ = (m == 1) ? 0.92f : ((m == 2) ? 1.15f : ((m == 3) ? 1.75f : 0.78f));
        if (lpfHz < 19600.0f)
        {
            eqLpf2x.setLowPass (lpfHz, filterQ);
            eqLpf1x.setLowPass (lpfHz, filterQ);
        }
        else
        {
            eqLpf2x.setBypass();
            eqLpf1x.setBypass();
        }
    }

    void configureDynamics (int compType, float thresholdDb, bool useScFilter, bool linkStereo)
    {
        dyn1x.configure (compType, thresholdDb, useScFilter, linkStereo);
    }

    struct ChainSettings
    {
        bool hqOversampling = true;
        int routingOrder = 0; // 0: EQ -> Comp, 1: Comp -> EQ
        bool eqOn = true;
        bool compOn = true;
        float compMix = 0.40f;
        bool parallelOn = false;
        float parallelAmount = 0.35f;
        int driveMode = 0;
        float driveAmount = 0.20f;
    };

    void processBlock (juce::AudioBuffer<float>& buffer, const ChainSettings& s)
    {
        if (buffer.getNumChannels() < 2 || buffer.getNumSamples() <= 0) return;

        if (! hqInitialized)
        {
            lastHqActive = s.hqOversampling;
            hqInitialized = true;
        }
        else if (s.hqOversampling != lastHqActive)
        {
            oversampling.reset();
            eqHigh2x.reset();  eqHigh1x.reset();
            eqLpf2x.reset();   eqLpf1x.reset();
            drive2x.reset();   drive1x.reset();
            eqColor2x.reset(); eqColor1x.reset();
            lastHqActive = s.hqOversampling;
        }

        const bool driveActive    = (s.driveAmount > 0.003f);
        const int  eqMode         = eqLin1x.getMode();
        const float eqLofiAmt     = s.eqOn ? eqLin1x.getLofiDrive() : 0.0f;
        const bool eqColorActive  = (eqLofiAmt > 0.002f && eqMode > 0);
        const bool eqHighActive   = s.eqOn && eqHigh2x.isActive();
        const bool eqLpfActive    = s.eqOn && eqLpf2x.isActive();
        const bool parallelActive = s.parallelOn && (s.parallelAmount > 0.001f);
        const bool compBeforeEq   = (s.routingOrder == 1);

        const int n = buffer.getNumSamples();
        auto* ptrL = buffer.getWritePointer (0);
        auto* ptrR = buffer.getWritePointer (1);

        auto runEqLinear1x = [&] ()
        {
            if (s.eqOn)
                eqLin1x.processStereoBlock (ptrL, ptrR, n);
        };

        auto runDynamics1x = [&] ()
        {
            if (! (s.compOn || parallelActive))
            {
                activeGrDb.store (0.0f, std::memory_order_relaxed);
                return;
            }
            float maxGr = 0.0f;
            if (s.compOn)
                dyn1x.processStereoBlock (ptrL, ptrR, n, s.compMix, maxGr);
            if (parallelActive)
                dyn1x.processParallelCrushBlock (ptrL, ptrR, n, s.parallelAmount);
            dyn1x.publishGr (maxGr);
            activeGrDb.store (maxGr, std::memory_order_relaxed);
        };

        auto runNonlinearStage = [&] ()
        {
            if (! (eqHighActive || driveActive || eqColorActive || eqLpfActive))
            {
                if (s.hqOversampling && bypassLatencySamples > 0)
                {
                    constexpr int kXfade = 32;
                    alignas(16) float xfPreL[kXfade], xfPreR[kXfade];
                    const bool doXfade = (! wasBypassedHq);
                    const int  xfN     = doXfade ? std::min (n, kXfade) : 0;

                    if (doXfade)
                    {
                        for (int i = 0; i < xfN; ++i)
                        {
                            xfPreL[i] = ptrL[i];
                            xfPreR[i] = ptrR[i];
                        }
                        std::fill (bypassDelayL.begin(), bypassDelayL.end(), ptrL[0]);
                        std::fill (bypassDelayR.begin(), bypassDelayR.end(), ptrR[0]);
                        bypassWritePos = 0;
                        wasBypassedHq = true;
                    }

                    const size_t len = bypassDelayL.size();
                    for (int i = 0; i < n; ++i)
                    {
                        const size_t readPos = (bypassWritePos + len - static_cast<size_t> (bypassLatencySamples)) % len;
                        bypassDelayL[bypassWritePos] = ptrL[i];
                        bypassDelayR[bypassWritePos] = ptrR[i];
                        ptrL[i] = bypassDelayL[readPos];
                        ptrR[i] = bypassDelayR[readPos];
                        bypassWritePos = (bypassWritePos + 1) % len;
                    }

                    if (doXfade && xfN > 0)
                    {
                        const float invXf = 1.0f / static_cast<float> (xfN);
                        for (int i = 0; i < xfN; ++i)
                        {
                            const float t = static_cast<float> (i + 1) * invXf;
                            ptrL[i] = xfPreL[i] * (1.0f - t) + ptrL[i] * t;
                            ptrR[i] = xfPreR[i] * (1.0f - t) + ptrR[i] * t;
                        }
                    }
                }
                return;
            }

            if (s.hqOversampling)
            {
                constexpr int kXfade = 32;
                alignas(16) float xfDryL[kXfade], xfDryR[kXfade];
                const bool doXfade = wasBypassedHq && (bypassLatencySamples > 0);
                const int  xfN     = doXfade ? std::min (n, kXfade) : 0;

                if (wasBypassedHq)
                {
                    if (doXfade)
                    {
                        const size_t len = bypassDelayL.size();
                        for (int i = 0; i < xfN; ++i)
                        {
                            const size_t readPos = (bypassWritePos + len - static_cast<size_t> (bypassLatencySamples)) % len;
                            bypassDelayL[bypassWritePos] = ptrL[i];
                            bypassDelayR[bypassWritePos] = ptrR[i];
                            xfDryL[i] = bypassDelayL[readPos];
                            xfDryR[i] = bypassDelayR[readPos];
                            bypassWritePos = (bypassWritePos + 1) % len;
                        }
                    }
                    oversampling.reset();
                    wasBypassedHq = false;
                }

                juce::dsp::AudioBlock<float> block (buffer);
                auto upBlock = oversampling.processSamplesUp (block);
                auto* uL = upBlock.getChannelPointer (0);
                auto* uR = upBlock.getChannelPointer (1);
                const size_t upN = upBlock.getNumSamples();

                // Banda 6 (12 kHz) -> CyberDrive -> Lo-Fi Color -> LPF final (2x HQ libre de cramping!)
                if (eqHighActive)
                    eqHigh2x.processStereoBlock (uL, uR, static_cast<int> (upN));
                if (driveActive)
                    drive2x.processStereoBlock (uL, uR, upN, s.driveMode, s.driveAmount);
                if (eqColorActive)
                    eqColor2x.processStereoBlock (uL, uR, upN, eqMode, eqLofiAmt);
                if (eqLpfActive)
                    eqLpf2x.processStereoBlock (uL, uR, static_cast<int> (upN));

                oversampling.processSamplesDown (block);

                if (doXfade && xfN > 0)
                {
                    const float invXf = 1.0f / static_cast<float> (xfN);
                    for (int i = 0; i < xfN; ++i)
                    {
                        const float t = static_cast<float> (i + 1) * invXf;
                        ptrL[i] = xfDryL[i] * (1.0f - t) + ptrL[i] * t;
                        ptrR[i] = xfDryR[i] * (1.0f - t) + ptrR[i] * t;
                    }
                }
            }
            else
            {
                const auto uN = static_cast<size_t> (n);
                if (eqHighActive)
                    eqHigh1x.processStereoBlock (ptrL, ptrR, n);
                if (driveActive)
                    drive1x.processStereoBlock (ptrL, ptrR, uN, s.driveMode, s.driveAmount);
                if (eqColorActive)
                    eqColor1x.processStereoBlock (ptrL, ptrR, uN, eqMode, eqLofiAmt);
                if (eqLpfActive)
                    eqLpf1x.processStereoBlock (ptrL, ptrR, n);
            }
        };

        if (compBeforeEq)
        {
            runDynamics1x();
            runEqLinear1x();
            runNonlinearStage();
        }
        else
        {
            runEqLinear1x();
            runNonlinearStage();
            runDynamics1x();
        }
    }

private:
    juce::dsp::Oversampling<float> oversampling;
    std::vector<float> bypassDelayL, bypassDelayR;
    int bypassLatencySamples = 0;
    size_t bypassWritePos = 0;
    bool wasBypassedHq = false;

    LoFiGraphicEqLinear eqLin1x;
    LoFiEqHighStage eqHigh2x, eqHigh1x;
    TptSvfStereo eqLpf2x, eqLpf1x;
    CyberDynamicsStage dyn1x;

    CyberDriveStage drive2x, drive1x;
    LoFiEqColorStage eqColor2x, eqColor1x;

    bool hqInitialized = false;
    bool lastHqActive = true;
    std::atomic<float> activeGrDb { 0.0f };
};
