// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// The light level that the game's character light reads in place of the game's. The light is as strong
// as 1.5 + 96 * level.

cbuffer CharacterLightLevel : register(b0)
{
    float HighestLevel;
    // 1 with Fade in the Dark, else 0.
    float Fades;
};

Texture2D<float> GameLevel : register(t0);
RWTexture2D<float> LightLevel : register(u0);

[numthreads(1, 1, 1)]
void main()
{
    const float gameLevel = GameLevel[uint2(0, 0)];
    // min() alone would turn a level that is no number into the highest one. FXC makes a comparison of the two that
    // same min().
    const bool number = (asuint(gameLevel) & 0x7fffffffu) <= 0x7f800000u;
    const float level = number ? min(gameLevel, HighestLevel) : gameLevel;
    // In the dark the 1.5 outshines everything, so below a level of 0.02 this takes back what it has over
    // 75 * level.
    LightLevel[uint2(0, 0)] = level - Fades * max(1.5f - 75.0f * level, 0.0f) / 96.0f;
}
