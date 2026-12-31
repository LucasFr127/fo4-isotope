// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SceneObserver.hpp"

#include "DirectCallPatch.hpp"
#include "FO4Isotope/config/SceneSettings.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "VtableSlot.hpp"

#include <RE/Fallout.h>
#include <REX/FModule.h>
#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <utility>

namespace {

// Dusk moves in steps too small to see, so the settings change only every few seconds.
constexpr double kNightSteps{256.0};
// Places nest two or three deep. The bound ends a loop that a broken plugin makes.
constexpr int kDeepestPlace{16};

std::atomic<bool> g_ready{};
// What was published last, and the room it names, with whether that had loaded. Only the thread that draws touches
// them, which during a loading screen is another one than in play.
fo4hdr::GameScene g_scene;
const RE::TESObjectCELL* g_room{};
bool g_roomLoaded{};
bool g_published{};

struct SkyCopy
{
    float hour{};
    // When sunrise begins and ends and sunset begins and ends, in ten minutes.
    std::array<std::uint8_t, 4> sunTimes{};
    // How many hours before the first and after the last of them the game changes its colors.
    float margin{};
    bool climate{};
    bool lightsScene{};
    RE::TESObjectCELL* room{};
    bool roomLoaded{};
};

struct RecordCopy
{
    std::uint32_t number{};
    std::array<char, 260> plugin{};
    std::array<char, 256> name{};
};

// The game's program sets this to half an hour, but its master file to two, and a mod may change it again.
[[nodiscard]] float ColorChangeMargin()
{
    static const RE::Setting* setting{};
    auto* const settings = RE::GameSettingCollection::GetSingleton();
    if (!setting && settings) setting = settings->GetSetting("fDaytimeColorExtension");
    return setting ? setting->GetFloat() : 2.0F;
}

[[nodiscard]] bool ReadSky(SkyCopy& copy) noexcept
{
    __try
    {
        const auto* world = RE::TES::GetSingleton();
        const auto* sky = world ? world->sky : nullptr;
        if (!sky) return false;
        copy.hour = sky->currentGameHour;
        copy.lightsScene = sky->mode.get() == RE::Sky::Mode::kFull;
        copy.room = world->interiorCell;
        copy.roomLoaded = copy.room && copy.room->IsAttached();
        const auto* climate = sky->currentClimate;
        copy.climate = climate != nullptr;
        if (!climate) return true;
        copy.sunTimes = {climate->sunriseBegin, climate->sunriseEnd, climate->sunsetBegin, climate->sunsetEnd};
        copy.margin = ColorChangeMargin();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

[[nodiscard]] bool ReadRecord(RE::TESForm& form, const RE::TESFullName& named, RecordCopy& copy) noexcept
{
    __try
    {
        // What the game makes up while it runs belongs to no plugin.
        const auto* plugin = form.GetFile(0);
        if (!plugin) return false;
        copy.number = form.GetLocalFormID();
        (void)strncpy_s(copy.plugin.data(), copy.plugin.size(), plugin->filename, _TRUNCATE);
        const auto* name = named.GetFullName();
        if (name) (void)strncpy_s(copy.name.data(), copy.name.size(), name, _TRUNCATE);
        return copy.number != 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The game gives a whole world a location too, such as the Commonwealth's, which says no more than Interior.
[[nodiscard]] bool StandsForWorld(const RE::BGSLocation* location)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return false;
    return std::ranges::any_of(data->GetFormArray<RE::TESWorldSpace>(), [location](const RE::TESWorldSpace* world) {
        if (!world || world->parentWorld) return false;
        return world->location == location;
    });
}

// The widest place around a room, or null.
[[nodiscard]] RE::BGSLocation* FindPlace(const RE::TESObjectCELL& room) noexcept
{
    __try
    {
        RE::BGSLocation* place{};
        auto* location = room.GetLocation();
        for (int depth = 0; location && depth < kDeepestPlace && !StandsForWorld(location); ++depth)
        {
            place = location;
            location = location->parentLoc;
        }
        return place;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

void Name(fo4hdr::GameRecord& record, std::string& name, const RecordCopy& copy)
{
    record = {.plugin = copy.plugin.data(), .number = copy.number};
    name = copy.name.data();
}

void NameRoom(fo4hdr::GameScene& scene, RE::TESObjectCELL* room)
{
    scene.room = scene.place = {};
    scene.roomName.clear();
    scene.placeName.clear();
    if (!room) return;
    RecordCopy copy;
    if (ReadRecord(*room, *room, copy)) Name(scene.room, scene.roomName, copy);
    auto* const place = FindPlace(*room);
    copy = {};
    if (place && ReadRecord(*place, *place, copy)) Name(scene.place, scene.placeName, copy);
}

[[nodiscard]] double Night(const SkyCopy& sky) noexcept
{
    if (!sky.climate) return 0.0;
    std::array<double, 4> hours{};
    std::ranges::transform(sky.sunTimes, hours.begin(), [](std::uint8_t time) { return time / 6.0; });
    return std::round(fo4hdr::NightShare(sky.hour, hours, sky.margin) * kNightSteps) / kNightSteps;
}

// Whether an interior lights the scene, and how much night it is otherwise.
[[nodiscard]] std::pair<bool, double> SceneLight(const SkyCopy& sky) noexcept
{
    if (sky.room && !sky.lightsScene) return {true, 0.0};
    return {false, Night(sky)};
}

void Publish(const SkyCopy& sky)
{
    const auto light = SceneLight(sky);
    // A room can have another place while it loads.
    const bool entered = !g_published || std::pair{sky.room, sky.roomLoaded} != std::pair{g_room, g_roomLoaded};
    if (!entered && light == std::pair{g_scene.interior, g_scene.night}) return;
    // Until the end, so that the next frame tries again where memory runs out on the way.
    g_published = false;
    if (entered) NameRoom(g_scene, sky.room);
    std::tie(g_scene.interior, g_scene.night) = light;
    std::tie(g_room, g_roomLoaded) = std::pair{sky.room, sky.roomLoaded};
    fo4hdr::PublishGameScene(g_scene);
    g_published = true;
}

// Whether all this reads and calls lies where the game keeps such things. The startup log gives the first that
// does not.
[[nodiscard]] bool Mapped()
{
    namespace vtable_slot = fo4hdr::game::vtable_slot;
    const auto module = REX::FModule::GetExecutingModule();
    const auto lies = [](std::uintptr_t address, bool right) {
        if (!right) fo4hdr::game::direct_call_patch::RecordSiteMismatch(address, {});
        return right;
    };
    const auto pointer = [&](std::uintptr_t address) {
        return lies(address, vtable_slot::InSection(module, ".data", address, sizeof(void*)));
    };
    const auto function = [&](std::uintptr_t address) {
        return lies(address, vtable_slot::IsGameCode(module, address));
    };
    return pointer(RE::ID::TES::Singleton.address()) && pointer(RE::ID::TESDataHandler::Singleton.address()) &&
        pointer(RE::ID::Setting::GameSettingCollection::Singleton.address()) &&
        function(RE::ID::TESObjectCELL::GetLocation.address()) && function(RE::ID::TESForm::GetFile.address());
}

}  // namespace

namespace fo4hdr::game {

bool InitializeSceneObserver(bool requested) noexcept
{
    if (!requested) return false;
    try { g_ready.store(Mapped(), std::memory_order_release); }
    catch (...) {}
    const bool ready = g_ready.load(std::memory_order_acquire);
    SetGameSceneKnown(ready);
    return ready;
}

void ObserveScene() noexcept
{
    if (!g_ready.load(std::memory_order_acquire)) return;
    SkyCopy sky;
    if (!ReadSky(sky)) return;
    try { Publish(sky); }
    catch (...) {}
}

}  // namespace fo4hdr::game
