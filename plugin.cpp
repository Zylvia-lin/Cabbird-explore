#include "world_scanner.hpp"

#include "cabbird/sdk/config_save_queue.hpp"
#include "cabbird/sdk/cpp.hpp"
#include "cabbird/sdk/localization.hpp"
#include "cabbird/sdk/services/ui_resources.h"

#include <nlohmann/json.hpp>

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

namespace sdk = cabbird::sdk;
using namespace world_explorer;
using Json = nlohmann::json;
using sdk::Ok;
using sdk::StringView;
using sdk::Succeeded;

constexpr auto kPluginId = "cabbird.world-explorer";
constexpr auto kConfigName = "world-explorer-settings";

struct Settings {
    std::array<int, 3> groups{1, 1, 1}; // 0 = Puzzle, 1 = Chest, 2 = Special pickups
    int hideCompleted{1};
    int hideUnknown{0};
    int hideIgnored{1};
    int sortMode{0}; // 0 = Nearest-neighbor route, 1 = Nearest to player, 2 = Map ID
    int refreshAoi{1};
    float landingOffsetY{1.0f};
    float maximumDistance{0.0f};
    std::uint32_t nextHotkey{0};
    std::uint32_t prevHotkey{0};
    std::uint32_t scanHotkey{0};
    std::uint32_t pageSize{15};
    std::string search;
    std::vector<std::string> disabledSubKeys;
    std::vector<std::string> ignoredTargets;

    bool operator==(const Settings&) const = default;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings, groups, hideCompleted, hideUnknown, hideIgnored, sortMode,
                                                refreshAoi, landingOffsetY, maximumDistance, nextHotkey, prevHotkey,
                                                scanHotkey, pageSize, search, disabledSubKeys, ignoredTargets)

Json BuildSchema() {
    const Json toggle = {{"type", "integer"}, {"minimum", 0}, {"maximum", 1}};
    return {
        {"type", "object"},
        {"additionalProperties", false},
        {"properties",
         {{"groups", {{"type", "array"}, {"minItems", 3}, {"maxItems", 3}, {"items", toggle}}},
          {"hideCompleted", toggle},
          {"hideUnknown", toggle},
          {"hideIgnored", toggle},
          {"sortMode", {{"type", "integer"}, {"minimum", 0}, {"maximum", 2}}},
          {"refreshAoi", toggle},
          {"landingOffsetY", {{"type", "number"}, {"minimum", -2.0}, {"maximum", 10.0}}},
          {"maximumDistance", {{"type", "number"}, {"minimum", 0.0}, {"maximum", 10000.0}}},
          {"nextHotkey", {{"type", "integer"}, {"minimum", 0}, {"maximum", 255}}},
          {"prevHotkey", {{"type", "integer"}, {"minimum", 0}, {"maximum", 255}}},
          {"scanHotkey", {{"type", "integer"}, {"minimum", 0}, {"maximum", 255}}},
          {"pageSize", {{"type", "integer"}, {"minimum", 1}, {"maximum", 64}}},
          {"search", {{"type", "string"}, {"maxLength", 255}}},
          {"disabledSubKeys",
           {{"type", "array"}, {"maxItems", 256}, {"items", {{"type", "string"}, {"maxLength", 128}}}}},
          {"ignoredTargets",
           {{"type", "array"}, {"maxItems", 4096}, {"items", {{"type", "string"}, {"maxLength", 64}}}}}}},
    };
}

bool ToggleValid(int v) { return v == 0 || v == 1; }

bool SettingsValid(const Settings& s) {
    return std::all_of(s.groups.begin(), s.groups.end(), ToggleValid) && ToggleValid(s.hideCompleted) &&
           ToggleValid(s.hideUnknown) && ToggleValid(s.hideIgnored) && s.sortMode >= 0 && s.sortMode <= 2 &&
           ToggleValid(s.refreshAoi) && std::isfinite(s.landingOffsetY) && s.landingOffsetY >= -2.0f &&
           s.landingOffsetY <= 10.0f && std::isfinite(s.maximumDistance) && s.maximumDistance >= 0.0f &&
           s.maximumDistance <= 10000.0f && s.nextHotkey <= 255 && s.prevHotkey <= 255 && s.scanHotkey <= 255 &&
           s.pageSize >= 1 && s.pageSize <= 64 && s.search.size() <= 255 && s.disabledSubKeys.size() <= 256 &&
           s.ignoredTargets.size() <= 4096;
}

struct SubCategoryInfo {
    std::string subKey;
    TargetGroup group{TargetGroup::Pickup};
    std::string rawType;
    std::string catalogCategory;
    std::int32_t catalogTypeId{};
    std::uint32_t totalCount{};
    std::uint32_t incompleteCount{};
};

struct ViewSnapshot {
    std::int32_t worldId{};
    bool scanning{};
    bool scanValid{};
    bool playerValid{};
    std::array<double, 3> playerPos{};
    std::size_t totalScanned{};
    std::size_t completedCount{};
    std::size_t currentIndex{};
    bool hasTeleported{};
    std::int32_t lastTeleportMapId{};
    std::vector<SubCategoryInfo> subCategories;
    std::vector<Target> filteredTargets;
};

enum class CaptureTarget : std::uint8_t {
    None = 0,
    NextKey = 1,
    PrevKey = 2,
    ScanKey = 3,
};

class ConfigStore final {
public:
    CabbirdStatusV1 Bind(const CabbirdHostApiV1* host, std::string_view id, const Json& schema) {
        const auto cfg = sdk::Host(host).Query<CabbirdConfigServiceV1>(CABBIRD_CONFIG_SERVICE_V1_ID);
        const auto sched = sdk::Host(host).Query<CabbirdSchedulerServiceV1>(CABBIRD_SCHEDULER_SERVICE_V1_ID);
        config_ = cfg && cfg->struct_size >= sizeof(CabbirdConfigServiceV1) ? cfg.get() : nullptr;
        const auto* scheduler = sched && sched->struct_size >= sizeof(CabbirdSchedulerServiceV1) ? sched.get() : nullptr;
        if (!config_ || !config_->register_schema || !config_->read || !config_->write_atomic || !scheduler ||
            !scheduler->schedule)
            return {CABBIRD_STATUS_V1_UNAVAILABLE, 0, {}};
        id_ = id;
        const auto text = schema.dump();
        CabbirdGenerationHandleV1 handle{};
        const auto status = config_->register_schema(
            config_->user, StringView(id_), kSchemaVersion,
            {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}, &handle);
        if (Succeeded(status)) queue_.Bind(host, config_, id_, kSchemaVersion);
        return status;
    }

    std::optional<Json> Read() const {
        std::size_t size{};
        std::uint32_t version{};
        if (!Succeeded(config_->read(config_->user, StringView(id_), &version, {nullptr, 0}, &size)) ||
            version != kSchemaVersion || size == 0 || size > 64 * 1024)
            return {};
        std::vector<std::uint8_t> bytes(size);
        if (!Succeeded(config_->read(config_->user, StringView(id_), &version, {bytes.data(), bytes.size()}, &size)) ||
            version != kSchemaVersion || size > bytes.size())
            return {};
        return Json::parse(bytes.begin(), bytes.begin() + size);
    }

    bool Queue(const Json& value) { return queue_.Queue(value.dump()); }
    bool Stop() noexcept { return queue_.Flush(); }

private:
    static constexpr std::uint32_t kSchemaVersion = 2;
    const CabbirdConfigServiceV1* config_{};
    std::string id_;
    sdk::ConfigSaveQueue queue_;
};

struct Context {
    explicit Context(const CabbirdHostApiV1* host) : text(host) {}

    sdk::Localizer text;
    const CabbirdCoreServiceV1* core{};
    const CabbirdUiServiceV1* ui{};
    const CabbirdWindowServiceV1* windows{};
    const CabbirdInputServiceV1* input{};
    const CabbirdIl2CppServiceV1* il2cpp{};
    const CabbirdUnityPlayerServiceV1* player{};
    const CabbirdUnityPlayerTeleportServiceV1* teleport{};
    ConfigStore configStore;
    CabbirdGenerationHandleV1 window{};

    std::mutex settingsMutex;
    Settings settings;
    CabbirdGenerationHandleV1 nextHotkeyHandle{};
    CabbirdGenerationHandleV1 prevHotkeyHandle{};
    CabbirdGenerationHandleV1 scanHotkeyHandle{};
    CaptureTarget captureTarget{CaptureTarget::None};
    std::uint32_t hotkeyErrorCode{};
    std::array<std::uint8_t, 32> captureKeys{};

    std::atomic<bool> running{false};
    std::atomic<std::shared_ptr<const Settings>> options;
    std::atomic<std::shared_ptr<const ViewSnapshot>> snapshot;

    // UI/Hotkey -> Game commands.
    std::atomic<bool> scanRequested{false};
    std::atomic<int> stepDelta{0};
    std::atomic<bool> resetProgressRequested{false};
    std::atomic<std::int32_t> directTeleportMapId{0};
    std::atomic<bool> viewDirty{true};

    // Game-domain state.
    WorldScanner scanner;
    bool scanInProgress{false};
    bool scanValid{false};
    std::uint64_t sceneGeneration{};
    std::int32_t scannedWorldId{};
    std::vector<Target> scannedTargets;
    std::vector<Target> filteredTargets;
    std::size_t currentIndex{};
    bool hasTeleported{false};
    std::int32_t lastTeleportMapId{};
    bool autoScanAttempted{false};
    std::string lastErrorLogged;

    // Render-domain transient pagination state.
    std::uint32_t currentPage{0};
    bool saveErrorLogged{false};
};

CabbirdStatusV1 Status(std::uint32_t code) noexcept { return {code, 0, {}}; }

template <class T>
const T* QueryService(const CabbirdHostApiV1* host, std::string_view id) {
    const auto service = sdk::Host(host).Query<T>(id);
    return service && service->struct_size >= sizeof(T) ? service.get() : nullptr;
}

void LogMessage(const Context& c, std::uint32_t level, std::string_view msg) {
    if (c.core && c.core->log) c.core->log(c.core->user, level, StringView(msg));
}

bool KeyBitDown(const std::array<std::uint8_t, 32>& keys, unsigned vk) noexcept {
    return vk < 256U && (keys[vk >> 3U] & (1U << (vk & 7U))) != 0;
}

std::array<std::uint8_t, 32> SampleCaptureKeys(const Context& c) noexcept {
    std::array<std::uint8_t, 32> keys{};
    if (c.input && c.input->snapshot) {
        CabbirdInputSnapshotV1 snap{sizeof(snap)};
        if (Succeeded(c.input->snapshot(c.input->user, &snap)) && snap.sequence != 0) {
            std::memcpy(keys.data(), snap.keys, sizeof(keys));
            return keys;
        }
    }
    // Fallback for non-injected preview host where InputService has no live game frames.
    for (std::uint32_t vk = VK_BACK; vk < 256U; ++vk) {
        if ((GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) != 0)
            keys[vk >> 3U] |= static_cast<std::uint8_t>(1U << (vk & 7U));
    }
    return keys;
}

bool PlayerValid(const CabbirdUnityPlayerSnapshotV1& p) noexcept {
    return (p.flags & CABBIRD_UNITY_PLAYER_V1_VALID) != 0 && p.entity_id != 0;
}

double DistanceSq(const std::array<double, 3>& a, const std::array<double, 3>& b) noexcept {
    const double dx = a[0] - b[0];
    const double dy = a[1] - b[1];
    const double dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

double Distance(const std::array<double, 3>& a, const std::array<double, 3>& b) noexcept {
    return std::sqrt(DistanceSq(a, b));
}

std::string IgnoreKey(std::int32_t worldId, std::int32_t mapId) {
    return std::to_string(worldId) + ":" + std::to_string(mapId);
}

std::string FormatNumber(double value, int decimals) {
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, value);
    return buf;
}

std::string SubCategoryDisplayName(const sdk::Localizer& text, const std::string& rawType,
                                   const std::string& catalogCategory, std::int32_t catalogTypeId) {
    if (!catalogCategory.empty()) return catalogCategory;
    if (catalogTypeId > 0) {
        const auto idText = std::to_string(catalogTypeId);
        const std::array<std::string_view, 1> args{idText};
        return text.Format("sub.catalog_id", "Collection type {0}", args);
    }
    if (rawType == "ChestWooden") return text.Text("sub.chest_wooden", "Wooden chest");
    if (rawType == "ChestSilver") return text.Text("sub.chest_silver", "Silver chest");
    if (rawType == "ChestIron") return text.Text("sub.chest_iron", "Iron chest");
    if (rawType == "ChestGold") return text.Text("sub.chest_gold", "Gold chest");
    if (rawType == "ChestEnemies") return text.Text("sub.chest_enemies", "Enemy chest");
    if (rawType == "Chest") return text.Text("sub.chest", "Chest");
    if (rawType == "PuzzleChestItem") return text.Text("sub.puzzle_chest", "Puzzle chest");
    if (rawType == "PlayableBreakableItem") return text.Text("sub.playable_breakable", "Puzzle breakable");
    if (rawType == "AOIItemPlayable") return text.Text("sub.aoi_playable", "Puzzle mechanism");
    if (rawType == "AOIItem_PlayableObject") return text.Text("sub.aoi_playable_obj", "Puzzle object");
    if (rawType == "Oculus") return text.Text("sub.oculus", "Oculus");
    if (rawType == "KiboEgg") return text.Text("sub.kibo_egg", "Kibo egg");
    if (rawType == "BreakableItem") return text.Text("sub.breakable", "Breakable item");
    if (rawType == "PickUpBookAction") return text.Text("sub.pickup_book", "Book");
    if (rawType == "PickupAstraxiomAction") return text.Text("sub.pickup_astraxiom", "Astraxiom");
    if (rawType == "RepairWorldItemAction" || rawType == "ChangeUnitStateAction")
        return text.Text("sub.puzzle_repair", "Repairable puzzle");
    if (rawType == "DirectSendMessageAction" || rawType == "SetWorldObjComplete")
        return text.Text("sub.chest_interact", "Interactive chest");
    return rawType.empty() ? text.Text("sub.unknown", "Other") : rawType;
}

std::string TargetDisplayName(const sdk::Localizer& text, const Target& t) {
    if (!t.catalogName.empty()) return t.catalogName;
    return SubCategoryDisplayName(text, t.rawType, t.catalogCategory, t.catalogTypeId) + " #" +
           std::to_string(t.mapId);
}

bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    const auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                                [](char a, char b) {
                                    return std::tolower(static_cast<unsigned char>(a)) ==
                                           std::tolower(static_cast<unsigned char>(b));
                                });
    return it != haystack.end();
}

// ============================================================================
// Hotkey Registration & Formatting
// ============================================================================

void QueueSaveLocked(Context& c) {
    c.options.store(std::make_shared<const Settings>(c.settings));
    c.viewDirty.store(true, std::memory_order_release);
    if (!c.configStore.Queue(Json(c.settings)) && !c.saveErrorLogged) {
        c.saveErrorLogged = true;
        LogMessage(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING,
                   c.text.Text("log.save_failed", "World Explorer: settings could not be queued for saving"));
    }
}

void CABBIRD_CALL OnNextHotkey(void* raw, CabbirdGenerationHandleV1 handle, const CabbirdInputSnapshotV1*) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        std::scoped_lock lock(c.settingsMutex);
        if (!c.running.load(std::memory_order_acquire) || c.captureTarget != CaptureTarget::None ||
            handle.id != c.nextHotkeyHandle.id)
            return;
        c.stepDelta.fetch_add(1, std::memory_order_acq_rel);
    } catch (...) {
    }
}

void CABBIRD_CALL OnPrevHotkey(void* raw, CabbirdGenerationHandleV1 handle, const CabbirdInputSnapshotV1*) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        std::scoped_lock lock(c.settingsMutex);
        if (!c.running.load(std::memory_order_acquire) || c.captureTarget != CaptureTarget::None ||
            handle.id != c.prevHotkeyHandle.id)
            return;
        c.stepDelta.fetch_sub(1, std::memory_order_acq_rel);
    } catch (...) {
    }
}

void CABBIRD_CALL OnScanHotkey(void* raw, CabbirdGenerationHandleV1 handle, const CabbirdInputSnapshotV1*) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        std::scoped_lock lock(c.settingsMutex);
        if (!c.running.load(std::memory_order_acquire) || c.captureTarget != CaptureTarget::None ||
            handle.id != c.scanHotkeyHandle.id)
            return;
        c.scanRequested.store(true, std::memory_order_release);
    } catch (...) {
    }
}

CabbirdStatusV1 BindSingleHotkey(Context& c, CabbirdGenerationHandleV1& slot, const char* idPrefix, std::uint32_t vk,
                                 CabbirdHotkeyCallbackV1 cb) {
    if (!c.input || !c.input->register_hotkey || !c.input->release_hotkey)
        return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
    CabbirdGenerationHandleV1 next{};
    if (vk != 0) {
        const std::string id = std::string(idPrefix) + "." + std::to_string(vk);
        CabbirdHotkeySpecV1 spec{sizeof(spec)};
        spec.id = StringView(id);
        spec.virtual_key = vk;
        spec.flags = CABBIRD_HOTKEY_V1_ALLOW_EXTRA_MODIFIERS;
        const auto status = c.input->register_hotkey(c.input->user, &spec, cb, &c, &next);
        if (!Succeeded(status)) return status;
    }
    if (slot.id != 0) {
        const auto status = c.input->release_hotkey(c.input->user, slot);
        if (!Succeeded(status) && status.code != CABBIRD_STATUS_V1_NOT_FOUND) {
            if (next.id != 0) static_cast<void>(c.input->release_hotkey(c.input->user, next));
            return status;
        }
    }
    slot = next;
    return Ok();
}

std::string FormatVirtualKey(const Context& c, std::uint32_t key) {
    if (key == 0) return c.text.Text("hotkey.none", "Unassigned");
    const auto scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    const auto param = static_cast<LONG>(((scan & 0xFFU) << 16U) | ((scan & 0xFF00U) ? (1U << 24U) : 0U));
    wchar_t name[64]{};
    if (GetKeyNameTextW(param, name, static_cast<int>(std::size(name))) > 0) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
        if (size > 1) {
            std::string result(static_cast<std::size_t>(size), '\0');
            WideCharToMultiByte(CP_UTF8, 0, name, -1, result.data(), size, nullptr, nullptr);
            result.pop_back();
            return result;
        }
    }
    const std::string keyText = std::to_string(key);
    const std::array<std::string_view, 1> args{keyText};
    return c.text.Format("hotkey.key", "Key {0}", args);
}

// ============================================================================
// Game-Domain Filtering, Sorting & Navigation
// ============================================================================

void RebuildFilteredAndPublish(Context& c, const CabbirdUnityPlayerSnapshotV1& playerSnap) {
    const auto opts = c.options.load();
    const Settings s = opts ? *opts : Settings{};

    std::unordered_set<std::string> disabledSet(s.disabledSubKeys.begin(), s.disabledSubKeys.end());
    std::unordered_set<std::string> ignoredSet(s.ignoredTargets.begin(), s.ignoredTargets.end());

    std::map<std::string, SubCategoryInfo> subMap;
    std::size_t completedTotal = 0;

    std::vector<Target> filtered;
    filtered.reserve(c.scannedTargets.size());

    const bool pValid = PlayerValid(playerSnap);
    const std::array<double, 3> pPos{playerSnap.position[0], playerSnap.position[1], playerSnap.position[2]};

    for (const auto& t : c.scannedTargets) {
        if (!t.classified) continue;
        if (t.completion == CompletionState::Complete) ++completedTotal;

        auto& info = subMap[t.subKey];
        if (info.subKey.empty()) {
            info.subKey = t.subKey;
            info.group = t.group;
            info.rawType = t.rawType;
            info.catalogCategory = t.catalogCategory;
            info.catalogTypeId = t.catalogTypeId;
        }
        ++info.totalCount;
        if (t.completion != CompletionState::Complete) ++info.incompleteCount;

        const auto gIdx = static_cast<std::size_t>(t.group);
        if (gIdx >= 3 || !s.groups[gIdx]) continue;
        if (disabledSet.contains(t.subKey)) continue;
        if (s.hideCompleted && t.completion == CompletionState::Complete) continue;
        if (s.hideUnknown && t.completion == CompletionState::Unknown) continue;
        if (s.hideIgnored && ignoredSet.contains(IgnoreKey(t.worldId, t.mapId))) continue;
        if (s.maximumDistance > 0.0f && pValid && Distance(t.position, pPos) > s.maximumDistance) continue;

        if (!s.search.empty()) {
            const auto display = TargetDisplayName(c.text, t);
            const auto subLabel = SubCategoryDisplayName(c.text, t.rawType, t.catalogCategory, t.catalogTypeId);
            const auto idStr = std::to_string(t.mapId);
            if (!ContainsCaseInsensitive(display, s.search) && !ContainsCaseInsensitive(subLabel, s.search) &&
                !ContainsCaseInsensitive(t.rawType, s.search) && !ContainsCaseInsensitive(idStr, s.search))
                continue;
        }

        filtered.push_back(t);
    }

    // Sort according to user preference.
    if (s.sortMode == 2 || !pValid) {
        std::sort(filtered.begin(), filtered.end(), [](const Target& a, const Target& b) {
            if (a.group != b.group) return static_cast<int>(a.group) < static_cast<int>(b.group);
            return a.mapId < b.mapId;
        });
    } else if (s.sortMode == 1) {
        std::sort(filtered.begin(), filtered.end(), [&](const Target& a, const Target& b) {
            return DistanceSq(a.position, pPos) < DistanceSq(b.position, pPos);
        });
    } else {
        // Greedy nearest-neighbor route starting from the player's current position.
        std::vector<Target> ordered;
        ordered.reserve(filtered.size());
        std::vector<bool> used(filtered.size(), false);
        std::array<double, 3> cursor = pPos;
        for (std::size_t step = 0; step < filtered.size(); ++step) {
            std::size_t bestIdx = filtered.size();
            double bestDist = 0.0;
            for (std::size_t i = 0; i < filtered.size(); ++i) {
                if (used[i]) continue;
                const double d = DistanceSq(filtered[i].position, cursor);
                if (bestIdx == filtered.size() || d < bestDist) {
                    bestDist = d;
                    bestIdx = i;
                }
            }
            if (bestIdx == filtered.size()) break;
            used[bestIdx] = true;
            cursor = filtered[bestIdx].position;
            ordered.push_back(std::move(filtered[bestIdx]));
        }
        filtered = std::move(ordered);
    }

    // Preserve cursor position across filter updates when possible.
    if (c.lastTeleportMapId > 0) {
        bool found = false;
        for (std::size_t i = 0; i < filtered.size(); ++i) {
            if (filtered[i].mapId == c.lastTeleportMapId) {
                c.currentIndex = i;
                found = true;
                break;
            }
        }
        if (!found) {
            if (c.currentIndex >= filtered.size()) c.currentIndex = 0;
            c.hasTeleported = false;
        }
    } else if (c.currentIndex >= filtered.size()) {
        c.currentIndex = 0;
        c.hasTeleported = false;
    }

    c.filteredTargets = std::move(filtered);

    auto snap = std::make_shared<ViewSnapshot>();
    snap->worldId = c.scannedWorldId;
    snap->scanning = c.scanInProgress;
    snap->scanValid = c.scanValid;
    snap->playerValid = pValid;
    snap->playerPos = pPos;
    snap->totalScanned = c.scannedTargets.size();
    snap->completedCount = completedTotal;
    snap->currentIndex = c.currentIndex;
    snap->hasTeleported = c.hasTeleported;
    snap->lastTeleportMapId = c.lastTeleportMapId;
    snap->subCategories.reserve(subMap.size());
    for (auto& [key, info] : subMap) snap->subCategories.push_back(std::move(info));
    std::sort(snap->subCategories.begin(), snap->subCategories.end(),
              [](const SubCategoryInfo& a, const SubCategoryInfo& b) {
                  if (a.group != b.group) return static_cast<int>(a.group) < static_cast<int>(b.group);
                  return a.totalCount > b.totalCount;
              });
    snap->filteredTargets = c.filteredTargets;

    c.snapshot.store(std::move(snap), std::memory_order_release);
    c.viewDirty.store(false, std::memory_order_release);
}

bool IssueTeleport(Context& c, const Runtime& runtime, const Target& target, const Settings& s) {
    if (!c.teleport || !c.teleport->teleport) return false;
    CabbirdUnityPlayerWriteRequestV1 req{sizeof(req)};
    req.flags = CABBIRD_UNITY_PLAYER_WRITE_V1_NONE;
    req.entity_id = 0;
    req.position[0] = target.position[0];
    req.position[1] = target.position[1] + static_cast<double>(s.landingOffsetY);
    req.position[2] = target.position[2];
    const auto status = c.teleport->teleport(c.teleport->user, &req);
    if (!Succeeded(status)) {
        const std::string detail = "World Explorer: teleport request failed (status=" + std::to_string(status.code) + ")";
        LogMessage(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, detail);
        return false;
    }
    if (s.refreshAoi) c.scanner.RefreshAoi(runtime, target.position);
    return true;
}

void MarkTargetCompleteInScan(Context& c, std::int32_t mapId) {
    for (auto& t : c.scannedTargets) {
        if (t.mapId == mapId) {
            t.completion = CompletionState::Complete;
            break;
        }
    }
}

CabbirdStatusV1 CABBIRD_CALL GameTick(void* raw, const CabbirdIl2CppApiV1* api) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        if (!api || api->struct_size < sizeof(*api) || api->api_version != 1)
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        const Runtime runtime(*api);

        CabbirdUnityPlayerSnapshotV1 playerSnap{sizeof(playerSnap)};
        if (c.player && c.player->snapshot) static_cast<void>(c.player->snapshot(c.player->user, &playerSnap));
        const bool live = PlayerValid(playerSnap);

        // Invalidate scan when scene/world changes.
        if (live && c.sceneGeneration != playerSnap.generation) {
            c.sceneGeneration = playerSnap.generation;
            if (c.scanValid && !c.scanner.IsCurrentWorld(runtime, c.scannedWorldId)) {
                c.scanValid = false;
                c.scannedTargets.clear();
                c.filteredTargets.clear();
                c.currentIndex = 0;
                c.hasTeleported = false;
                c.lastTeleportMapId = 0;
                c.autoScanAttempted = false;
                c.viewDirty.store(true, std::memory_order_release);
            }
        }

        // Start a new scan if requested (or first time entering a prepared world).
        if (live && !c.scanInProgress && !c.scanValid && !c.autoScanAttempted) {
            c.autoScanAttempted = true;
            c.scanRequested.store(true, std::memory_order_release);
        }

        if (c.scanRequested.exchange(false, std::memory_order_acq_rel)) {
            if (c.scanner.BeginScan(runtime)) {
                c.scanInProgress = true;
                c.viewDirty.store(true, std::memory_order_release);
            } else if (!c.scanner.LastError().empty() && c.scanner.LastError() != c.lastErrorLogged) {
                c.lastErrorLogged = std::string(c.scanner.LastError());
                LogMessage(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "World Explorer: " + c.lastErrorLogged);
            }
        }

        // Advance incremental scan.
        if (c.scanInProgress) {
            std::vector<Target> scanned;
            const auto state = c.scanner.Step(runtime, scanned);
            if (state == ScanState::Complete) {
                c.scanInProgress = false;
                c.scanValid = true;
                c.scannedWorldId = c.scanner.ScannedWorldId();
                c.scannedTargets = std::move(scanned);
                c.currentIndex = 0;
                c.hasTeleported = false;
                c.lastTeleportMapId = 0;
                c.viewDirty.store(true, std::memory_order_release);
                const std::string info = "World Explorer: scan completed worldId=" + std::to_string(c.scannedWorldId) +
                                         " targets=" + std::to_string(c.scannedTargets.size());
                LogMessage(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, info);
            } else if (state == ScanState::Unavailable) {
                c.scanInProgress = false;
                c.viewDirty.store(true, std::memory_order_release);
            }
        }

        if (c.resetProgressRequested.exchange(false, std::memory_order_acq_rel)) {
            c.currentIndex = 0;
            c.hasTeleported = false;
            c.lastTeleportMapId = 0;
            c.viewDirty.store(true, std::memory_order_release);
        }

        if (c.viewDirty.load(std::memory_order_acquire)) RebuildFilteredAndPublish(c, playerSnap);

        // Handle direct row teleport.
        if (const auto directId = c.directTeleportMapId.exchange(0, std::memory_order_acq_rel);
            directId > 0 && live && c.scanValid) {
            const auto opts = c.options.load();
            const Settings s = opts ? *opts : Settings{};
            for (std::size_t i = 0; i < c.filteredTargets.size(); ++i) {
                if (c.filteredTargets[i].mapId == directId) {
                    if (IssueTeleport(c, runtime, c.filteredTargets[i], s)) {
                        c.currentIndex = i;
                        c.hasTeleported = true;
                        c.lastTeleportMapId = directId;
                        RebuildFilteredAndPublish(c, playerSnap);
                    }
                    break;
                }
            }
        }

        // Handle sequential hotkey/button teleport (+1 next / -1 prev).
        if (const int delta = c.stepDelta.exchange(0, std::memory_order_acq_rel); delta != 0 && live) {
            if (!c.scanValid && !c.scanInProgress) {
                c.scanRequested.store(true, std::memory_order_release);
                return Ok();
            }
            if (!c.filteredTargets.empty()) {
                const auto opts = c.options.load();
                const Settings s = opts ? *opts : Settings{};
                const std::size_t count = c.filteredTargets.size();
                const int dir = delta > 0 ? 1 : -1;

                std::size_t candidate = c.currentIndex < count ? c.currentIndex : 0;
                if (dir > 0) {
                    if (c.hasTeleported) {
                        if (candidate + 1 < count)
                            ++candidate;
                        else
                            candidate = count - 1;
                    }
                } else {
                    if (candidate > 0) --candidate;
                }

                bool completedAny = false;
                bool teleported = false;
                for (std::size_t tries = 0; tries < count; ++tries) {
                    const auto& target = c.filteredTargets[candidate];
                    if (s.hideCompleted) {
                        const auto liveState = c.scanner.QueryCompletion(runtime, target.mapId, target.worldId);
                        if (liveState == CompletionState::Complete) {
                            MarkTargetCompleteInScan(c, target.mapId);
                            completedAny = true;
                            if (dir > 0) {
                                if (candidate + 1 < count)
                                    ++candidate;
                                else
                                    break;
                            } else {
                                if (candidate > 0)
                                    --candidate;
                                else
                                    break;
                            }
                            continue;
                        }
                    }
                    if (IssueTeleport(c, runtime, target, s)) {
                        c.currentIndex = candidate;
                        c.hasTeleported = true;
                        c.lastTeleportMapId = target.mapId;
                        teleported = true;
                    }
                    break;
                }

                if (completedAny || teleported) RebuildFilteredAndPublish(c, playerSnap);
            }
        }

        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
    }
}

// ============================================================================
// Render-Domain UI
// ============================================================================

void PollHotkeyCaptureLocked(Context& c) {
    if (c.captureTarget == CaptureTarget::None || !c.ui) return;
    if ((c.ui->frame_state(c.ui->user) & CABBIRD_UI_FRAME_V1_WINDOW_FOCUSED) == 0) {
        c.captureTarget = CaptureTarget::None;
        return;
    }
    const auto keys = SampleCaptureKeys(c);

    for (std::uint32_t vk = VK_BACK; vk < 256U; ++vk) {
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LSHIFT || vk == VK_RSHIFT ||
            vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU || !KeyBitDown(keys, vk) ||
            KeyBitDown(c.captureKeys, vk))
            continue;
        const CaptureTarget target = c.captureTarget;
        c.captureTarget = CaptureTarget::None;
        if (vk == VK_ESCAPE) break;

        const std::uint32_t nextKey = (vk == VK_BACK) ? 0U : vk;
        auto unbindIfConflict = [&](std::uint32_t& otherKey, CabbirdGenerationHandleV1& otherHandle,
                                    const char* prefix, CabbirdHotkeyCallbackV1 cb) {
            if (nextKey != 0 && otherKey == nextKey) {
                static_cast<void>(BindSingleHotkey(c, otherHandle, prefix, 0, cb));
                otherKey = 0;
            }
        };

        auto applyHotkey = [&](std::uint32_t& settingKey, CabbirdGenerationHandleV1& handle, const char* prefix,
                               CabbirdHotkeyCallbackV1 cb) {
            const bool needBind = (nextKey != settingKey) || (nextKey != 0 && handle.id == 0);
            if (!needBind) {
                c.hotkeyErrorCode = 0;
                return;
            }
            const auto st = BindSingleHotkey(c, handle, prefix, nextKey, cb);
            if (Succeeded(st)) {
                settingKey = nextKey;
                c.hotkeyErrorCode = 0;
            } else if (st.code == CABBIRD_STATUS_V1_UNAVAILABLE) {
                // Offline preview host has no live input dispatcher: persist the key so it binds on game start.
                settingKey = nextKey;
                c.hotkeyErrorCode = 0;
            } else {
                c.hotkeyErrorCode = st.code;
            }
        };

        if (target == CaptureTarget::NextKey) {
            unbindIfConflict(c.settings.prevHotkey, c.prevHotkeyHandle, "world-explorer.prev", OnPrevHotkey);
            unbindIfConflict(c.settings.scanHotkey, c.scanHotkeyHandle, "world-explorer.scan", OnScanHotkey);
            applyHotkey(c.settings.nextHotkey, c.nextHotkeyHandle, "world-explorer.next", OnNextHotkey);
        } else if (target == CaptureTarget::PrevKey) {
            unbindIfConflict(c.settings.nextHotkey, c.nextHotkeyHandle, "world-explorer.next", OnNextHotkey);
            unbindIfConflict(c.settings.scanHotkey, c.scanHotkeyHandle, "world-explorer.scan", OnScanHotkey);
            applyHotkey(c.settings.prevHotkey, c.prevHotkeyHandle, "world-explorer.prev", OnPrevHotkey);
        } else if (target == CaptureTarget::ScanKey) {
            unbindIfConflict(c.settings.nextHotkey, c.nextHotkeyHandle, "world-explorer.next", OnNextHotkey);
            unbindIfConflict(c.settings.prevHotkey, c.prevHotkeyHandle, "world-explorer.prev", OnPrevHotkey);
            applyHotkey(c.settings.scanHotkey, c.scanHotkeyHandle, "world-explorer.scan", OnScanHotkey);
        }
        break;
    }
    c.captureKeys = keys;
}

void DrawHotkeyRowLocked(Context& c, const char* labelKey, const char* labelFallback, CaptureTarget target,
                         std::uint32_t currentVk, const char* widgetId) {
    const auto* ui = c.ui;
    ui->text(ui->user, StringView(c.text.Text(labelKey, labelFallback)));
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 10.0f);
    const bool capturing = (c.captureTarget == target);
    std::string btnLabel =
        capturing ? c.text.Text("hotkey.capture", "Press a key...") : FormatVirtualKey(c, currentVk);
    btnLabel += "###";
    btnLabel += widgetId;
    if (ui->button(ui->user, StringView(btnLabel), 140.0f, 0.0f)) {
        if (capturing) {
            c.captureTarget = CaptureTarget::None;
        } else {
            c.captureKeys = SampleCaptureKeys(c);
            c.captureTarget = target;
            c.hotkeyErrorCode = 0;
        }
    }
}

void DrawTargetsTabLocked(Context& c, const ViewSnapshot* snap) {
    const auto* ui = c.ui;
    auto& s = c.settings;

    ui->checkbox(ui->user, StringView(c.text.Text("group.puzzle", "Puzzles")), &s.groups[0]);
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 10.0f);
    ui->checkbox(ui->user, StringView(c.text.Text("group.chest", "Chests")), &s.groups[1]);
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 10.0f);
    ui->checkbox(ui->user, StringView(c.text.Text("group.pickup", "Pickups")), &s.groups[2]);
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 10.0f);
    ui->checkbox(ui->user, StringView(c.text.Text("filter.hide_completed", "Hide completed")), &s.hideCompleted);

    // Search box.
    std::array<char, 256> searchBuf{};
    std::memcpy(searchBuf.data(), s.search.data(), std::min(s.search.size(), searchBuf.size() - 1));
    if (ui->set_next_item_width) ui->set_next_item_width(ui->user, 220.0f);
    if (ui->input_text(ui->user, StringView(c.text.Text("filter.search", "Search")), searchBuf.data(), searchBuf.size(),
                       0)) {
        s.search = searchBuf.data();
        c.currentPage = 0;
    }

    // Sort mode selector buttons.
    ui->text(ui->user, StringView(c.text.Text("sort.label", "Order")));
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
    auto sortBtn = [&](int mode, const char* key, const char* fallback, const char* id) {
        const auto label = (s.sortMode == mode ? "[*] " : "") + c.text.Text(key, fallback) + "###" + id;
        if (ui->button(ui->user, StringView(label), 0.0f, 0.0f)) s.sortMode = mode;
    };
    sortBtn(0, "sort.route", "Nearest route", "sort-route");
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
    sortBtn(1, "sort.nearest", "Nearest", "sort-nearest");
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
    sortBtn(2, "sort.id", "Map ID", "sort-id");

    ui->separator(ui->user);

    if (!snap || snap->filteredTargets.empty()) {
        ui->text(ui->user, StringView(snap && snap->scanning
                                          ? c.text.Text("status.scanning", "Scanning current map...")
                                          : c.text.Text("status.empty", "No matching targets")));
        return;
    }

    const std::size_t total = snap->filteredTargets.size();
    const std::size_t pageSize = std::clamp<std::size_t>(s.pageSize, 1, 64);
    const std::size_t pages = std::max<std::size_t>(1, (total + pageSize - 1) / pageSize);
    if (c.currentPage >= pages) c.currentPage = static_cast<std::uint32_t>(pages - 1);
    const std::size_t begin = static_cast<std::size_t>(c.currentPage) * pageSize;
    const std::size_t end = std::min(total, begin + pageSize);

    if (ui->begin_table && ui->begin_table(ui->user, StringView("we-targets-table"), 5, 0, 0.0f, 0.0f)) {
        ui->table_next_row(ui->user);
        ui->table_next_column(ui->user);
        ui->text(ui->user, StringView(c.text.Text("table.category", "Category")));
        ui->table_next_column(ui->user);
        ui->text(ui->user, StringView(c.text.Text("table.name", "Name")));
        ui->table_next_column(ui->user);
        ui->text(ui->user, StringView(c.text.Text("table.state", "State")));
        ui->table_next_column(ui->user);
        ui->text(ui->user, StringView(c.text.Text("table.distance", "Distance")));
        ui->table_next_column(ui->user);
        ui->text(ui->user, StringView(c.text.Text("table.actions", "Actions")));

        for (std::size_t i = begin; i < end; ++i) {
            const auto& t = snap->filteredTargets[i];
            const bool isCurrent = (i == snap->currentIndex);
            ui->table_next_row(ui->user);

            ui->table_next_column(ui->user);
            const auto subLabel = SubCategoryDisplayName(c.text, t.rawType, t.catalogCategory, t.catalogTypeId);
            ui->text(ui->user, StringView(isCurrent ? ("> " + subLabel) : subLabel));

            ui->table_next_column(ui->user);
            ui->text(ui->user, StringView(TargetDisplayName(c.text, t)));

            ui->table_next_column(ui->user);
            const auto stateText =
                t.completion == CompletionState::Complete
                    ? c.text.Text("state.complete", "Done")
                    : t.completion == CompletionState::Incomplete
                          ? c.text.Text("state.incomplete", "Open")
                          : c.text.Text("state.unknown", "Unknown");
            ui->text(ui->user, StringView(stateText));

            ui->table_next_column(ui->user);
            const auto distText =
                snap->playerValid ? (FormatNumber(Distance(t.position, snap->playerPos), 1) + " m") : std::string("-");
            ui->text(ui->user, StringView(distText));

            ui->table_next_column(ui->user);
            const auto idStr = std::to_string(t.mapId);
            if (ui->button_enabled(ui->user, StringView(c.text.Label("action.teleport", "TP", "tp-" + idStr)), 0.0f,
                                   0.0f, snap->playerValid)) {
                c.directTeleportMapId.store(t.mapId, std::memory_order_release);
            }
            if (ui->same_line) ui->same_line(ui->user, 0.0f, 4.0f);
            const auto key = IgnoreKey(t.worldId, t.mapId);
            const auto ignoredIt = std::find(s.ignoredTargets.begin(), s.ignoredTargets.end(), key);
            const bool ignored = ignoredIt != s.ignoredTargets.end();
            const auto ignoreBtn = ignored ? c.text.Label("action.unignore", "Restore", "ig-" + idStr)
                                           : c.text.Label("action.ignore", "Ignore", "ig-" + idStr);
            if (ui->button(ui->user, StringView(ignoreBtn), 0.0f, 0.0f)) {
                if (ignored) {
                    s.ignoredTargets.erase(ignoredIt);
                } else if (s.ignoredTargets.size() < 4096) {
                    s.ignoredTargets.push_back(key);
                }
            }
        }
        ui->end_table(ui->user);
    }

    // Pagination controls.
    if (ui->button_enabled(ui->user, StringView(c.text.Text("page.prev", "Prev page")), 0.0f, 0.0f, c.currentPage > 0))
        --c.currentPage;
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
    const std::string pCur = std::to_string(c.currentPage + 1);
    const std::string pAll = std::to_string(pages);
    const std::array<std::string_view, 2> pageArgs{pCur, pAll};
    ui->text(ui->user, StringView(c.text.Format("page.indicator", "Page {0}/{1}", pageArgs)));
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
    if (ui->button_enabled(ui->user, StringView(c.text.Text("page.next", "Next page")), 0.0f, 0.0f,
                           c.currentPage + 1 < pages))
        ++c.currentPage;
}

void DrawFiltersTabLocked(Context& c, const ViewSnapshot* snap) {
    const auto* ui = c.ui;
    auto& s = c.settings;

    ui->checkbox(ui->user, StringView(c.text.Text("filter.hide_completed", "Hide completed")), &s.hideCompleted);
    ui->checkbox(ui->user, StringView(c.text.Text("filter.hide_unknown", "Hide unknown state")), &s.hideUnknown);
    ui->checkbox(ui->user, StringView(c.text.Text("filter.hide_ignored", "Hide manually ignored")), &s.hideIgnored);

    ui->slider_float(ui->user, StringView(c.text.Text("filter.max_distance", "Max distance (m, 0 = unlimited)")),
                     &s.maximumDistance, 0.0f, 10000.0f);

    const std::string igCount = std::to_string(s.ignoredTargets.size());
    const std::array<std::string_view, 1> igArgs{igCount};
    if (ui->button_enabled(ui->user, StringView(c.text.Format("filter.clear_ignored", "Clear ignored ({0})", igArgs)),
                           0.0f, 0.0f, !s.ignoredTargets.empty())) {
        s.ignoredTargets.clear();
    }

    ui->separator(ui->user);

    if (ui->button(ui->user, StringView(c.text.Text("filter.select_all", "Select all")), 0.0f, 0.0f)) {
        s.disabledSubKeys.clear();
    }
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
    if (ui->button(ui->user, StringView(c.text.Text("filter.select_none", "Deselect all")), 0.0f, 0.0f) && snap) {
        s.disabledSubKeys.clear();
        for (const auto& info : snap->subCategories) {
            if (s.disabledSubKeys.size() < 256) s.disabledSubKeys.push_back(info.subKey);
        }
    }

    if (!snap || snap->subCategories.empty()) return;

    auto drawGroupSection = [&](TargetGroup group, const char* titleKey, const char* titleFallback) {
        bool any = false;
        for (const auto& info : snap->subCategories) {
            if (info.group == group) {
                any = true;
                break;
            }
        }
        if (!any) return;
        ui->separator(ui->user);
        ui->text(ui->user, StringView(c.text.Text(titleKey, titleFallback)));
        for (const auto& info : snap->subCategories) {
            if (info.group != group) continue;
            auto it = std::find(s.disabledSubKeys.begin(), s.disabledSubKeys.end(), info.subKey);
            int enabled = (it == s.disabledSubKeys.end()) ? 1 : 0;
            const auto name = SubCategoryDisplayName(c.text, info.rawType, info.catalogCategory, info.catalogTypeId);
            const std::string openStr = std::to_string(info.incompleteCount);
            const std::string totStr = std::to_string(info.totalCount);
            const std::array<std::string_view, 3> rowArgs{name, openStr, totStr};
            const auto label =
                c.text.Format("filter.sub_row", "{0} ({1}/{2})", rowArgs) + "###sub-" + info.subKey;
            if (ui->checkbox(ui->user, StringView(label), &enabled)) {
                if (enabled) {
                    if (it != s.disabledSubKeys.end()) s.disabledSubKeys.erase(it);
                } else if (it == s.disabledSubKeys.end() && s.disabledSubKeys.size() < 256) {
                    s.disabledSubKeys.push_back(info.subKey);
                }
            }
        }
    };

    drawGroupSection(TargetGroup::Puzzle, "group.puzzle", "Puzzles");
    drawGroupSection(TargetGroup::Chest, "group.chest", "Chests");
    drawGroupSection(TargetGroup::Pickup, "group.pickup", "Pickups");
}

void DrawHotkeysTabLocked(Context& c) {
    const auto* ui = c.ui;
    auto& s = c.settings;

    DrawHotkeyRowLocked(c, "hotkey.next", "Teleport next hotkey", CaptureTarget::NextKey, s.nextHotkey, "hk-next");
    DrawHotkeyRowLocked(c, "hotkey.prev", "Teleport previous hotkey", CaptureTarget::PrevKey, s.prevHotkey, "hk-prev");
    DrawHotkeyRowLocked(c, "hotkey.scan", "Rescan map hotkey", CaptureTarget::ScanKey, s.scanHotkey, "hk-scan");

    if (c.hotkeyErrorCode == CABBIRD_STATUS_V1_CONFLICT)
        ui->text(ui->user, StringView(c.text.Text("hotkey.conflict", "Hotkey is already used by another plugin")));
    else if (c.hotkeyErrorCode != 0)
        ui->text(ui->user, StringView(c.text.Text("hotkey.error", "Could not register hotkey")));

    ui->separator(ui->user);
    ui->slider_float(ui->user, StringView(c.text.Text("teleport.offset_y", "Landing height offset (m)")),
                     &s.landingOffsetY, -2.0f, 10.0f);
    ui->checkbox(ui->user, StringView(c.text.Text("teleport.refresh_aoi", "Refresh AOI on teleport")), &s.refreshAoi);
    if (ui->input_uint32) {
        ui->input_uint32(ui->user, StringView(c.text.Text("settings.page_size", "Rows per page")), &s.pageSize, 1, 5);
        s.pageSize = std::clamp(s.pageSize, 1u, 64u);
    }
}

void CABBIRD_CALL Draw(void* raw, const CabbirdUiServiceV1*) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        if (!c.ui || !c.windows || !c.window.id) return;
        std::scoped_lock lock(c.settingsMutex);

        std::int32_t visible = 0;
        if (!Succeeded(c.windows->begin(c.windows->user, c.window, 0, &visible))) {
            c.captureTarget = CaptureTarget::None;
            return;
        }
        if (!visible) {
            c.captureTarget = CaptureTarget::None;
            static_cast<void>(c.windows->end(c.windows->user, c.window));
            return;
        }

        const Settings before = c.settings;
        PollHotkeyCaptureLocked(c);

        const auto snap = c.snapshot.load(std::memory_order_acquire);
        const auto* ui = c.ui;
        const bool canTeleport = snap && snap->playerValid && snap->scanValid && !snap->filteredTargets.empty();

        // Top action bar.
        const bool canScan = c.il2cpp != nullptr && (!snap || !snap->scanning);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.scan", "Scan map")), 0.0f, 0.0f, canScan)) {
            c.scanRequested.store(true, std::memory_order_release);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.next", "Next")), 0.0f, 0.0f, canTeleport)) {
            c.stepDelta.fetch_add(1, std::memory_order_acq_rel);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.prev", "Prev")), 0.0f, 0.0f, canTeleport)) {
            c.stepDelta.fetch_sub(1, std::memory_order_acq_rel);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.reset", "Reset")), 0.0f, 0.0f, canTeleport)) {
            c.resetProgressRequested.store(true, std::memory_order_release);
        }

        // Compact status summary.
        if (snap && snap->scanValid) {
            const std::string wId = std::to_string(snap->worldId);
            const std::string filt = std::to_string(snap->filteredTargets.size());
            const std::string tot = std::to_string(snap->totalScanned);
            const std::string cur = snap->filteredTargets.empty() ? "0" : std::to_string(snap->currentIndex + 1);
            const std::string done = std::to_string(snap->completedCount);
            const std::array<std::string_view, 5> sumArgs{wId, filt, tot, cur, done};
            ui->text(ui->user,
                     StringView(c.text.Format("status.summary", "Map {0} | Matched {1}/{2} | Index {3} | Done {4}",
                                              sumArgs)));
        }

        ui->separator(ui->user);

        if (ui->begin_tab_bar && ui->begin_tab_bar(ui->user, StringView("we-tabs"), 0)) {
            if (ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.targets", "Targets")), nullptr, 0, 1)) {
                DrawTargetsTabLocked(c, snap.get());
                ui->end_tab_item(ui->user);
            }
            if (ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.filters", "Filters")), nullptr, 0, 1)) {
                DrawFiltersTabLocked(c, snap.get());
                ui->end_tab_item(ui->user);
            }
            if (ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.hotkeys", "Hotkeys & Teleport")), nullptr, 0,
                                   1)) {
                DrawHotkeysTabLocked(c);
                ui->end_tab_item(ui->user);
            }
            ui->end_tab_bar(ui->user);
        }

        c.windows->end(c.windows->user, c.window);

        if (c.settings != before) QueueSaveLocked(c);
    } catch (...) {
    }
}

void CABBIRD_CALL Update(void* raw, double) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        if (!c.running.load(std::memory_order_acquire) || !c.il2cpp || !c.il2cpp->with_runtime) return;
        static_cast<void>(c.il2cpp->with_runtime(c.il2cpp->user, GameTick, &c));
    } catch (...) {
    }
}

// ============================================================================
// Lifecycle
// ============================================================================

CabbirdStatusV1 CABBIRD_CALL Load(const CabbirdHostApiV1* host, void** output) noexcept {
    if (!host || !output) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *output = nullptr;
    try {
        auto c = std::make_unique<Context>(host);
        c->core = QueryService<CabbirdCoreServiceV1>(host, CABBIRD_CORE_SERVICE_V1_ID);
        c->ui = QueryService<CabbirdUiServiceV1>(host, CABBIRD_UI_SERVICE_V1_ID);
        c->windows = QueryService<CabbirdWindowServiceV1>(host, CABBIRD_WINDOW_SERVICE_V1_ID);
        c->input = QueryService<CabbirdInputServiceV1>(host, CABBIRD_INPUT_SERVICE_V1_ID);
        c->il2cpp = QueryService<CabbirdIl2CppServiceV1>(host, CABBIRD_IL2CPP_SERVICE_V1_ID);
        c->player = QueryService<CabbirdUnityPlayerServiceV1>(host, CABBIRD_UNITY_PLAYER_SERVICE_V1_ID);
        c->teleport =
            QueryService<CabbirdUnityPlayerTeleportServiceV1>(host, CABBIRD_UNITY_PLAYER_TELEPORT_SERVICE_V1_ID);

        if (!c->core || !c->core->log || !c->ui || !c->ui->text || !c->ui->button || !c->ui->button_enabled ||
            !c->ui->checkbox || !c->ui->slider_float || !c->ui->input_text || !c->ui->separator || !c->windows ||
            !c->windows->register_window || !c->windows->release_window || !c->windows->begin || !c->windows->end ||
            !c->input || !c->input->snapshot || !c->input->register_hotkey || !c->input->release_hotkey)
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);

        if (c->il2cpp && (!c->il2cpp->with_runtime || !c->il2cpp->release_handles)) c->il2cpp = nullptr;
        if (c->player && !c->player->snapshot) c->player = nullptr;
        if (c->teleport && !c->teleport->teleport) c->teleport = nullptr;

        const auto bound = c->configStore.Bind(host, kConfigName, BuildSchema());
        if (!Succeeded(bound)) return bound;

        try {
            if (const auto stored = c->configStore.Read()) {
                const auto parsed = stored->get<Settings>();
                if (SettingsValid(parsed)) c->settings = parsed;
            }
        } catch (...) {
        }

        c->options.store(std::make_shared<const Settings>(c->settings));
        *output = c.release();
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL Start(void* raw) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        CabbirdWindowSpecV1 spec{sizeof(spec)};
        spec.id = StringView(kPluginId);
        const auto title = c.text.Text("window.title", "World Explorer");
        spec.title = StringView(title);
        spec.initial_width = 660.0f;
        spec.initial_height = 560.0f;
        spec.minimum_width = 480.0f;
        spec.minimum_height = 360.0f;
        spec.default_open = 1;
        const auto winStatus = c.windows->register_window(c.windows->user, &spec, &c.window);
        if (!Succeeded(winStatus)) return winStatus;

        {
            std::scoped_lock lock(c.settingsMutex);
            if (c.settings.nextHotkey != 0)
                static_cast<void>(BindSingleHotkey(c, c.nextHotkeyHandle, "world-explorer.next", c.settings.nextHotkey,
                                                   OnNextHotkey));
            if (c.settings.prevHotkey != 0)
                static_cast<void>(BindSingleHotkey(c, c.prevHotkeyHandle, "world-explorer.prev", c.settings.prevHotkey,
                                                   OnPrevHotkey));
            if (c.settings.scanHotkey != 0)
                static_cast<void>(BindSingleHotkey(c, c.scanHotkeyHandle, "world-explorer.scan", c.settings.scanHotkey,
                                                   OnScanHotkey));
        }

        c.running.store(true, std::memory_order_release);
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL Stop(void* raw, std::uint32_t) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        c.running.store(false, std::memory_order_release);

        auto status = Ok();
        {
            std::scoped_lock lock(c.settingsMutex);
            c.captureTarget = CaptureTarget::None;
            static_cast<void>(BindSingleHotkey(c, c.nextHotkeyHandle, "world-explorer.next", 0, OnNextHotkey));
            static_cast<void>(BindSingleHotkey(c, c.prevHotkeyHandle, "world-explorer.prev", 0, OnPrevHotkey));
            static_cast<void>(BindSingleHotkey(c, c.scanHotkeyHandle, "world-explorer.scan", 0, OnScanHotkey));
        }

        c.scanner.Cancel(c.il2cpp);

        if (!c.configStore.Stop()) status = Status(CABBIRD_STATUS_V1_FAILED);

        if (c.window.id != 0) {
            const auto released = c.windows->release_window(c.windows->user, c.window);
            if (Succeeded(released) || released.code == CABBIRD_STATUS_V1_NOT_FOUND)
                c.window = {};
            else
                status = released;
        }
        return status;
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

void CABBIRD_CALL Unload(void* raw) noexcept {
    try {
        delete static_cast<Context*>(raw);
    } catch (...) {
    }
}

} // namespace

CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1* d) {
    if (!d || d->struct_size < sizeof(*d)) return {CABBIRD_STATUS_V1_INVALID_ARGUMENT, 0, {}};
    *d = {sizeof(*d),
          CABBIRD_PLUGIN_API_V1_MAJOR,
          CABBIRD_PLUGIN_API_V1_MINOR,
          cabbird::sdk::StringView(kPluginId),
          cabbird::sdk::StringView("World Explorer"),
          cabbird::sdk::StringView("Cabbird"),
          cabbird::sdk::StringView("1.0.0"),
          Load,
          Start,
          Stop,
          Unload,
          Update,
          Draw};
    return cabbird::sdk::Ok();
}
