// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace fo4hdr::game::detail {

// A matrix by rows that takes a point, as a row, into the picture: x across it and w its distance from the camera.
using ViewProjection = std::array<std::array<float, 4>, 4>;

// What the game keeps around each mesh, here with the camera's place as the origin.
struct Ball
{
    std::array<float, 3> center{};
    float radius{};
};

// How many units the picture's width spans at the nearest point of a ball, or 0 where the ball reaches the camera.
[[nodiscard]] inline float NearestViewWidth(const ViewProjection& matrix, const Ball& ball) noexcept
{
    const auto length = [&matrix](std::size_t column) {
        return std::hypot(matrix[0][column], matrix[1][column], matrix[2][column]);
    };
    const auto& center = ball.center;
    const float middle = center[0] * matrix[0][3] + center[1] * matrix[1][3] + center[2] * matrix[2][3] + matrix[3][3];
    const float nearest = middle - ball.radius * length(3);
    return nearest > 0.0F ? 2.0F * nearest / length(0) : 0.0F;
}

// The part of the picture that a ball covers, as EffectDraw has it, or all of it where the ball reaches the camera. A
// plane through the camera touches the ball at each edge.
[[nodiscard]] inline std::array<float, 4> CoveredPicture(const ViewProjection& matrix, const Ball& ball) noexcept
{
    const auto middle = [&](std::size_t column) {
        const auto& center = ball.center;
        return center[0] * matrix[0][column] + center[1] * matrix[1][column] + center[2] * matrix[2][column] +
            matrix[3][column];
    };
    // The product of what two columns make of the ball's middle, less that of its radius.
    const auto product = [&](std::size_t first, std::size_t second) {
        const float along = matrix[0][first] * matrix[0][second] + matrix[1][first] * matrix[1][second] +
            matrix[2][first] * matrix[2][second];
        return middle(first) * middle(second) - ball.radius * ball.radius * along;
    };
    const float ahead = product(3, 3);
    if (!((std::min)({ball.radius, middle(3), ahead}) > 0.0F)) return {0.0F, 0.0F, 1.0F, 1.0F};
    std::array<float, 4> area{};
    for (std::size_t axis = 0; axis < 2; ++axis)
    {
        const float across = product(axis, 3);
        const float reach = std::sqrt((std::max)(across * across - product(axis, axis) * ahead, 0.0F));
        // The picture's rows count from its upper edge.
        const float half = axis == 0 ? 0.5F : -0.5F;
        const auto [from, to] =
            std::minmax({0.5F + half * (across - reach) / ahead, 0.5F + half * (across + reach) / ahead});
        area[axis] = std::clamp(from, 0.0F, 1.0F);
        area[axis + 2] = std::clamp(to, 0.0F, 1.0F);
    }
    return area;
}

}  // namespace fo4hdr::game::detail
