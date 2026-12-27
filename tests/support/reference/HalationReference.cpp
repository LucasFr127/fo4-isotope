// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "HalationReference.hpp"

#include <algorithm>

namespace fo4hdr::tests::gpu {
namespace {

// The corners a pixel's light is shared between, and its share of each.
struct CornerShare
{
    std::size_t point;
    double weight;
};

[[nodiscard]] std::array<CornerShare, 4> Shares(const HalationPicture& picture, std::size_t pixel)
{
    const auto x = pixel % picture.size[0];
    const auto y = pixel / picture.size[0];
    const double right = (static_cast<double>(x % picture.block) + 0.5) / picture.block;
    const double down = (static_cast<double>(y % picture.block) + 0.5) / picture.block;
    const std::size_t row = picture.Blocks()[0] + 1U;
    const std::size_t corner = y / picture.block * row + x / picture.block;
    return {{{corner, (1.0 - right) * (1.0 - down)}, {corner + 1U, right * (1.0 - down)},
        {corner + row, (1.0 - right) * down}, {corner + row + 1U, right * down}}};
}

[[nodiscard]] double Seen(const std::array<float, 4>& layer, const Float4& color)
{
    return static_cast<double>(layer[0]) * color.red + static_cast<double>(layer[1]) * color.green +
        static_cast<double>(layer[2]) * color.blue;
}

// One way across the grid: its points, how far apart they lie in the light, and where the picture ends.
struct Axis
{
    std::size_t count;
    std::size_t step;
    double edge;
};

// One line of the grid, which the blur reads between its points.
struct Line
{
    const HalationLight& light;
    std::size_t first;
    Axis axis;

    void Add(double position, double weight, std::array<double, 2>& sum) const
    {
        const auto& [count, step, edge] = axis;
        while (position < 0.0 || position > edge) position = position < 0.0 ? -position : 2.0 * edge - position;
        const auto low = static_cast<std::size_t>(position);
        const double share = position - static_cast<double>(low);
        const auto& before = light[first + low * step];
        const auto& after = light[first + std::min(low + 1U, count - 1U) * step];
        for (std::size_t layer = 0; layer < sum.size(); ++layer)
            sum[layer] += weight * ((1.0 - share) * before[layer] + share * after[layer]);
    }
};

[[nodiscard]] HalationLight BlurredAlong(
    const HalationLight& light, const Axis& axis, std::span<const HalationReading, kHalationReadings> readings)
{
    HalationLight blurred(light.size());
    for (std::size_t point = 0; point < light.size(); ++point)
    {
        const auto along = point / axis.step % axis.count;
        const Line line{light, point - along * axis.step, axis};
        const auto middle = static_cast<double>(along);
        line.Add(middle, readings[0].weight, blurred[point]);
        for (const auto& reading : readings.subspan(1))
        {
            line.Add(middle - reading.offset, reading.weight, blurred[point]);
            line.Add(middle + reading.offset, reading.weight, blurred[point]);
        }
    }
    return blurred;
}

}  // namespace

std::array<unsigned, 2> HalationPicture::Blocks() const
{
    return {(size[0] + block - 1U) / block, (size[1] + block - 1U) / block};
}

std::size_t HalationPicture::BlockOf(std::size_t pixel) const
{
    return pixel / size[0] / block * Blocks()[0] + pixel % size[0] / block;
}

std::vector<double> HalationGains(const HalationPicture& picture, std::span<const LocalToneMappingCoefficient> fit)
{
    std::vector<double> screen(fit.size());
    std::vector<double> scene(fit.size());
    std::vector<double> squares(fit.size());
    for (std::size_t index = 0; index < picture.pixels.size(); ++index)
    {
        const auto& pixel = picture.pixels[index];
        const double luminance = LocalToneMappingLuminance({pixel.red, pixel.green, pixel.blue});
        const double exposed = picture.PipBoy(index) ? 0.0 : luminance * picture.exposure;
        const auto block = picture.BlockOf(index);
        screen[block] += picture.PipBoy(index) ? luminance : 0.0;
        scene[block] += exposed;
        squares[block] += exposed * exposed;
    }
    std::vector<double> gains;
    for (std::size_t block = 0; block < fit.size(); ++block)
    {
        const double average = scene[block] > 0.0 ? squares[block] / scene[block] : 0.0;
        const double gain = LocalToneMappingPixelGain(average, fit[block], LocalToneMappingConstants{});
        gains.push_back((scene[block] * gain + screen[block]) / (scene[block] + screen[block]));
    }
    return gains;
}

HalationLight HalationGathered(
    const HalationPicture& picture, const HalationShaderConstants& film, std::span<const double> gains)
{
    const auto blocks = picture.Blocks();
    HalationLight light((std::size_t{blocks[0]} + 1U) * (blocks[1] + 1U));
    std::vector<double> weights(light.size());
    for (std::size_t index = 0; index < picture.pixels.size(); ++index)
    {
        const auto& pixel = picture.pixels[index];
        // The Pip-Boy's screen is shown as it is, and its light is held as the scene would hold it.
        const double exposure = picture.PipBoy(index) ? 1.0 : picture.exposure;
        const double shown = std::max({pixel.red, pixel.green, pixel.blue}) * exposure;
        const double scale = gains[picture.BlockOf(index)] * exposure / picture.exposure *
            (shown > 100.0 ? 100.0 / shown : 1.0);
        for (const auto& [point, weight] : Shares(picture, index))
        {
            light[point][0] += weight * scale * Seen(film.redLayer, pixel);
            light[point][1] += weight * scale * Seen(film.greenLayer, pixel);
            weights[point] += weight;
        }
    }
    for (std::size_t point = 0; point < light.size(); ++point)
        light[point] = {light[point][0] / weights[point], light[point][1] / weights[point]};
    return light;
}

HalationLight HalationBlurred(const HalationPicture& picture, const HalationLight& light,
    std::span<const HalationReading, kHalationReadings> readings)
{
    const auto [blocksWide, blocksHigh] = picture.Blocks();
    const auto edge = [&picture](std::size_t axis) {
        return static_cast<double>(picture.size[axis]) / picture.block;
    };
    const auto rows = BlurredAlong(light, {blocksWide + 1U, 1U, edge(0)}, readings);
    return BlurredAlong(rows, {blocksHigh + 1U, blocksWide + 1U, edge(1)}, readings);
}

}  // namespace fo4hdr::tests::gpu
