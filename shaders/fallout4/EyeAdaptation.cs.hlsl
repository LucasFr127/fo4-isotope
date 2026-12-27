// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Auto Exposure's Speed and Full Adaptation: the game's eye adaptation step at another speed. The game's
// draw then reads this level at both of its inputs, for which its formula gives the level itself, and stores it.

cbuffer EyeAdaptation : register(b0)
{
    // As a factor on the game's own.
    float Speed;
    // 1 with Full Adaptation, else 0.
    float Full;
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
RWTexture2D<float> Level : register(u0);
RWTexture2D<float> State : register(u1);

// Texels of State: what the game's own step would hold by now, our level in stops, what the game's texture keeps of
// it, how far a fresh start has settled, 1 once it has arrived, and the part of a step that is still due. The zeros of
// a new texture are a fresh start.
static const uint2 kGame = uint2(0, 0);
static const uint2 kStops = uint2(1, 0);
static const uint2 kStored = uint2(2, 0);
static const uint2 kSettled = uint2(3, 0);
static const uint2 kDue = uint2(4, 0);

// The tone map adds this to the level, so darkness below it changes no exposure.
static const float kBlack = 0.001f;

bool Finite(float value)
{
    return (asuint(value) & 0x7f800000u) != 0x7f800000u;
}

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

[numthreads(1, 1, 1)]
void main()
{
    float reading = 0.0f;
    [loop]
    for (uint index = 0u; index < 16u; ++index)
    {
        const float2 at = 0.5f + GameSamples[index].xy * GameTexel.xy;
        const float light = Meter.SampleLevel(GameSampler, at, 0.0f).x;
        reading += Finite(light) ? light * GameSamples[index].z : 0.0f;
    }
    const float held = Kept[uint2(0, 0)].x;
    const float kept = Finite(held) ? held : reading;

    float game = State[kGame];
    float stops = State[kStops];
    float settled = State[kSettled];
    float due = State[kDue];
    const float stored = State[kStored];
    // After a load door the game leaves this step out for a frame and takes the plain reading. Its texture then holds
    // another level than ours, as it does when this pass begins. When the slider comes back from under 100%, the game's
    // step is ahead of our level, and the picture would jump to it.
    [branch]
    if (settled <= 0.0f || !Finite(stored) || Apart(kept, stored) || (Speed >= 1.0f && Apart(game, stored)))
    {
        game = kept;
        stops = log2(kept + kBlack);
        settled = 0.0f;
        due = 0.0f;
    }

    // A mod's adaptation speed past 100 can make the share more than the whole way.
    const float share = saturate(GameShare.z);
    const float left = 1.0f - share;
    const float before = game;
    [branch]
    if (Full > 0.0f)
    {
        game += (reading - game) * (Speed > 1.0f ? ShareGone(left, Speed) : share);
    }
    else
    {
        // What the texture drops of each step makes the game faster into the dark and ends it short of a brighter
        // level. One longer step would lose less, so above 100% the game's own runs that many times, on average where
        // that is no whole number.
        due += max(Speed, 1.0f);
        [loop]
        for (; due >= 1.0f; --due) game = Stored(game + (reading - game) * share);
    }
    const float aim = log2(game + kBlack);
    // The first reading of a new place can be far off, so a slow level keeps to the game's speed until that has
    // arrived, comes no closer, or has had the time to.
    settled = 1.0f - (1.0f - settled) * left;
    const bool arrived = abs(aim - log2(reading + kBlack)) < 0.25f;
    const bool stuck = share > 0.0f && game == before;
    if (settled > 0.95f && (arrived || stuck)) settled = 1.0f;
    float level = game;
    [branch]
    if (Speed < 1.0f && settled > 0.9999f)
    {
        // A second adaptation after the game's, in stops, so that a flash counts for less. The two time constants add
        // up to the game's over Speed. Slowing the game's own step would lose it in the texture.
        const float slow = stops + (aim - stops) * ShareGone(left, Speed / (1.0f - Speed));
        // The game's step can be far ahead, or still ahead when the light has gone. The picture goes no further than
        // the game would from here, and never away from the light in view. Toward the dark the game also gains what
        // its texture drops.
        const float shown = exp2(stops) - kBlack;
        const float reach = shown + (reading - shown) * share;
        const float limit = log2((Full > 0.0f || reading > shown ? reach : Stored(reach)) + kBlack);
        stops = clamp(slow, min(stops, limit), max(stops, limit));
        level = max(exp2(stops) - kBlack, 0.0f);
    }
    else
    {
        stops = aim;
    }
    // Rounding can leave a level just under a step of the game's texture, which would then keep the step below.
    level *= 1.0002f;

    State[kGame] = game;
    State[kStops] = stops;
    State[kStored] = Stored(level);
    State[kSettled] = settled;
    State[kDue] = due;
    Level[uint2(0, 0)] = level;
}
