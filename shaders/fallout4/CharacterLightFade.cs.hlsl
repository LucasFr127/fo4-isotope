// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Fade in the Dark: the light level that the game's character light reads in place of the game's.
// The light is as strong as 1.5 + 96 * level. In the dark the 1.5 outshines everything, so below a level of
// 0.02 this one takes back what the 1.5 has over 75 * level. From there up it is the game's own.

Texture2D<float> GameLevel : register(t0);
RWTexture2D<float> FadedLevel : register(u0);

[numthreads(1, 1, 1)]
void main()
{
    const float level = GameLevel[uint2(0, 0)];
    FadedLevel[uint2(0, 0)] = level - max(1.5f - 75.0f * level, 0.0f) / 96.0f;
}
