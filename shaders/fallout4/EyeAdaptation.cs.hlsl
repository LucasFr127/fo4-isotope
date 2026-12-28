// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Auto Exposure's Speed and Steady Exposure. At another speed the game's eye adaptation draw reads this level
// at both of its inputs, for which its formula gives the level itself, and stores it. Steady Exposure has a level of
// its own, which only the tone map reads.
#include "LightMeter.hlsli"

cbuffer EyeAdaptation : register(b0)
{
    // As a factor on the game's own.
    float Speed;
    // 1 where Steady Exposure has a histogram of the view, else 0.
    float Steady;
    // The most stops that its level goes toward light in this frame.
    float Pace;
    float Unused;
};

// The game's draw: the share of the way to the reading that it goes in this frame, 0 while a menu pauses the game,
// the size of a texel, and its samples' distances from the middle in texels, with their weights.
cbuffer GameStep : register(b2)
{
    float4 GameUnused;
    float4 GameShare;
    float4 GameUnusedToo[5];
    float4 GameTexel;
    float4 GameSamples[16];
};

SamplerState GameSampler : register(s0);
// The last step of the game's light meter, and the level its texture kept from the frame before.
Texture2D<float4> Meter : register(t0);
Texture2D<float4> Kept : register(t1);
// LightMeter.cs.hlsl's.
Texture2D<uint> Histogram : register(t2);
RWTexture2D<float> Level : register(u0);
RWTexture2D<float> State : register(u1);
RWTexture2D<float4> SteadyLevel : register(u2);

// Texels of State: what the game's own step would hold by now, our level in stops, what the game's texture keeps of
// it, how far a fresh start has settled, 1 once it has arrived, and the part of a step that is still due. Then 1 while
// Steady Exposure runs, what its level would be at 100% or more, and the level itself in stops. The zeros of a new
// texture are a fresh start.
static const uint2 kGame = uint2(0, 0);
static const uint2 kStops = uint2(1, 0);
static const uint2 kStored = uint2(2, 0);
static const uint2 kSettled = uint2(3, 0);
static const uint2 kDue = uint2(4, 0);
static const uint2 kSteady = uint2(5, 0);
static const uint2 kSteadyFast = uint2(6, 0);
static const uint2 kSteadyStops = uint2(7, 0);

// The tone map adds this to the level, so darkness below it changes no exposure.
static const float kBlack = 0.001f;
// Steady Exposure counts no spot as brighter than this many times the light in view.
static const float kBrightest = 4.0f;
// How far a start has settled in its first frame: over the 0 that asks for one, or a pause would start again in each.
static const float kStarted = 1.0e-6f;
// The bins read together: a loop of single reads waits out the latency of each.
static const uint kBatch = 16u;

// The game's texture keeps six bits of a level's mantissa and drops the rest.
float Stored(float level)
{
    return asfloat(asuint(level) & 0xfffe0000u);
}

// Whether two levels differ by more than a step of the game's texture.
bool Apart(float level, float other)
{
    return abs(level - other) > 0.02f * (level + kBlack);
}

// The share of the way gone after `times` as much time, where `left` of it is left after the frame's own.
float ShareGone(float left, float times)
{
    return 1.0f - exp2(times * log2(left));
}

// A level after this many of the game's steps toward a reading. What the texture drops of each makes it faster into the
// dark and ends it short of a brighter level.
float Stepped(float level, float reading, float share, uint steps)
{
    [loop]
    for (uint step = 0u; step < steps; ++step) level = Stored(level + (reading - level) * share);
    return level;
}

// A second adaptation after the game's, for a Speed under 100%, in stops, so that a flash counts for less. The two time
// constants add up to the game's over Speed. Slowing the game's own step would lose it in the texture.
float Slower(float stops, float aim, float reading, float share)
{
    const float slow = stops + (aim - stops) * ShareGone(1.0f - share, Speed / (1.0f - Speed));
    // The game's step can be far ahead, or still ahead when the light has gone. The picture goes no further than the
    // game would from here, and never away from the light in view. Toward the dark the game also gains what its texture
    // drops.
    const float shown = exp2(stops) - kBlack;
    const float reach = shown + (reading - shown) * share;
    const float limit = log2((reading <= shown ? Stored(reach) : reach) + kBlack);
    return clamp(slow, min(stops, limit), max(stops, limit));
}

// The light in view with nothing brighter than kBrightest times that light itself, from the game's reading of the same
// view. Counting a bright spot for less lowers the light and with it the limit, so the bins are taken from the
// brightest down until one is under it. Where none is over it, this is the game's reading.
float LightInView(float reading)
{
    float total = 0.0f;
    float sum = 0.0f;
    [loop]
    for (uint first = 0u; first < Fo4HdrMeterBins; first += kBatch)
    {
        [unroll]
        for (uint offset = 0u; offset < kBatch; ++offset)
        {
            total += float(Histogram.Load(int3(first + offset, 0, 0)));
            sum += float(Histogram.Load(int3(first + offset, 1, 0))) * Fo4HdrMeterBinLight(first + offset);
        }
    }
    const float plain = sum / max(total, 1.0f);
    float light = plain;
    // The light of the bins that are not over the limit, and the weight of those that are.
    float rest = sum;
    float over = 0.0f;
    bool searching = total > 0.0f;
    [loop]
    for (uint last = Fo4HdrMeterBins; last > 0u && searching; last -= kBatch)
    {
        [unroll]
        for (uint offset = 1u; offset <= kBatch; ++offset)
        {
            const float weight = float(Histogram.Load(int3(last - offset, 0, 0)));
            const float held = float(Histogram.Load(int3(last - offset, 1, 0))) * Fo4HdrMeterBinLight(last - offset);
            searching = searching && (weight == 0.0f || held > kBrightest * (light + kBlack) * weight);
            if (searching)
            {
                rest -= held;
                over += weight;
                light = (rest + kBrightest * kBlack * over) / (total - kBrightest * over);
            }
        }
    }
    return plain > 0.0f ? reading * (light / plain) : reading;
}

[numthreads(1, 1, 1)]
void main()
{
    float reading = 0.0f;
    [loop]
    for (uint index = 0u; index < 16u; ++index)
    {
        const float2 at = 0.5f + GameSamples[index].xy * GameTexel.xy;
        const float light = Meter.SampleLevel(GameSampler, at, 0.0f).x;
        reading += Fo4HdrMeterFinite(light) ? light * GameSamples[index].z : 0.0f;
    }
    const float held = Kept[uint2(0, 0)].x;
    const float kept = Fo4HdrMeterFinite(held) ? held : reading;

    float game = State[kGame];
    float stops = State[kStops];
    float settled = State[kSettled];
    float due = State[kDue];
    const float stored = State[kStored];
    // After a load door the game leaves this step out for a frame and takes the plain reading. Its texture then holds
    // another level than ours, as it does when this pass begins.
    const bool newPlace = settled <= 0.0f || !Fo4HdrMeterFinite(stored) || Apart(kept, stored);
    // When the slider comes back from under 100%, the game's step is ahead of our level, and the picture would jump to
    // it.
    [branch]
    if (newPlace || (Speed >= 1.0f && Apart(game, stored)))
    {
        game = kept;
        stops = log2(kept + kBlack);
        settled = newPlace ? kStarted : settled;
        due = 0.0f;
    }
    // For Steady Exposure alone the game's draw goes on writing its texture, which a card may round in another way
    // than this copy of it.
    if (Speed == 1.0f)
        game = kept;

    // A mod's adaptation speed past 100 can make the share more than the whole way.
    const float share = saturate(GameShare.z);
    const float left = 1.0f - share;
    const float before = game;
    // One longer step would lose less in the texture, so above 100% the game's own runs that many times, on average
    // where that is no whole number.
    due += max(Speed, 1.0f);
    const uint whole = uint(due);
    due -= float(whole);
    game = Stepped(game, reading, share, whole);
    const float aim = log2(game + kBlack);
    // The first reading of a new place can be far off, so a slow level keeps to the game's speed until that has
    // arrived, comes no closer, or has had the time to.
    settled = 1.0f - (1.0f - settled) * left;
    const bool arrived = abs(aim - log2(reading + kBlack)) < 0.25f;
    const bool stuck = share > 0.0f && game == before;
    if (settled > 0.95f && (arrived || stuck)) settled = 1.0f;
    const bool slow = Speed < 1.0f && settled > 0.9999f;
    float level = game;
    [branch]
    if (slow)
    {
        stops = Slower(stops, aim, reading, share);
        level = max(exp2(stops) - kBlack, 0.0f);
    }
    else
    {
        stops = aim;
    }
    // Rounding can leave a level just under a step of the game's texture, which would then keep the step below.
    level *= 1.0002f;

    [branch]
    if (Steady > 0.0f)
    {
        const float light = LightInView(reading);
        float steady = State[kSteadyStops];
        float fast = State[kSteadyFast];
        const float shown = exp2(steady) - kBlack;
        [branch]
        if (newPlace || State[kSteady] <= 0.0f)
        {
            fast = light;
            steady = log2(light + kBlack);
        }
        else if (Speed >= 1.0f && Apart(fast, shown))
        {
            fast = shown;
        }
        // The pace can leave the level between two of the texture's steps. A pause takes none, so that it stays there,
        // and toward light it does not fall back to the lower one.
        float next = Stepped(fast, light, share, share > 0.0f ? whole : 0u);
        next = light > fast ? max(next, fast) : next;
        // Not before the level has settled in a new place, for its first readings can be far too dark.
        fast = settled > 0.9999f ? min(next, (fast + kBlack) * exp2(Pace) - kBlack) : next;
        const float steadyAim = log2(fast + kBlack);
        // Under 100% the picture can be far behind that, and a higher Speed would catch up at the game's.
        steady = slow ? min(Slower(steady, steadyAim, light, share), steady + Pace) : steadyAim;
        State[kSteadyFast] = fast;
        State[kSteadyStops] = steady;
        SteadyLevel[uint2(0, 0)] = float4(max(exp2(steady) - kBlack, 0.0f), light, 0.0f, Fo4HdrSteadyLevel);
    }
    State[kSteady] = Steady;

    State[kGame] = game;
    State[kStops] = stops;
    State[kStored] = Stored(level);
    State[kSettled] = settled;
    State[kDue] = due;
    Level[uint2(0, 0)] = level;
}
