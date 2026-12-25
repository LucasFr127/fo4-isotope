// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SceneState.hpp"

#include "FO4Isotope/graphics/HdrRenderer.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <utility>

namespace fo4hdr {
namespace {

std::mutex g_publishing;
GameScene g_published;
std::atomic<std::uint64_t> g_revision{};
std::atomic<bool> g_known{};

GameScene g_seen;
std::uint64_t g_seenRevision{};

}  // namespace

void PublishGameScene(GameScene scene) noexcept
{
    const std::scoped_lock lock(g_publishing);
    g_published = std::move(scene);
    g_revision.fetch_add(1, std::memory_order_release);
}

void SetGameSceneKnown(bool known) noexcept
{
    g_known.store(known, std::memory_order_release);
}

const GameScene& ReadGameScene() noexcept
{
    if (g_revision.load(std::memory_order_acquire) != g_seenRevision)
    {
        const std::scoped_lock lock(g_publishing);
        g_seen = std::move(g_published);
        g_seenRevision = g_revision.load(std::memory_order_relaxed);
    }
    return g_seen;
}

StatusMessage GameSceneStatus() noexcept
{
    return g_known.load(std::memory_order_acquire) ? StatusMessage{} : kGameSceneMissingStatus;
}

ActiveScene SceneToShow() noexcept
{
    return SceneInPicture(ReadSceneSettings(), EditedScene(), ReadGameScene());
}

}  // namespace fo4hdr
