// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
namespace fo4hdr::game {
namespace detail {
template <class PooledString>
bool SameNativeRendererKey(const PooledString& name, const PooledString& canonical) noexcept
{
    static_assert(sizeof(PooledString) == sizeof(void*));
    const void* entry{};
    std::memcpy(&entry, &canonical, sizeof(entry));
    // Native renderer lookup compares pooled entries without following string leaves.
    return entry != nullptr && std::memcmp(&name, &canonical, sizeof(name)) == 0;
}
// In every frame the game hands over a function that it runs once its world is drawn. Ours takes
// its place and runs it.
template <class Camera>
class WorldDrawnPlace
{
public:
    using Function = void (*)(Camera*);

    // What to hand on. Ours, which another mod's hook may pass back, must not take the game's place,
    // or it would run itself without end.
    [[nodiscard]] Function Take(Function game, Function ours) noexcept
    {
        if (game == nullptr || game == ours) return game;
        game_.store(game, std::memory_order_release);
        return ours;
    }
    template <class Work>
    void Run(Camera* camera, Work work) const
    {
        work();
        if (const auto game = game_.load(std::memory_order_acquire)) game(camera);
    }

private:
    std::atomic<Function> game_{};
};
}
// Called once during validated F4SE plugin initialization, before rendering.
bool InitializeArmorUiObserver(bool requested, const void* trampolineInterface,
    std::uint32_t pluginHandle) noexcept;
bool InitializeScreenUiObserver(bool requested, const void* trampolineInterface,
    std::uint32_t pluginHandle) noexcept;
// Brackets the native deferred composite pass for scene-target initialization.
bool InitializeSceneCompositeObserver(bool requested, const void* trampolineInterface,
    std::uint32_t pluginHandle) noexcept;
// Tells the renderer when the world is drawn and neither an effect nor an upscaler has read the picture yet.
bool InitializeWorldDrawnObserver(bool requested, const void* trampolineInterface,
    std::uint32_t pluginHandle) noexcept;
}
