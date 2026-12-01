#pragma once

#include "cabbird/sdk/cpp.hpp"
#include "cabbird/sdk/il2cpp.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace world_explorer {

using Runtime = cabbird::sdk::il2cpp::Context;
using Object = CabbirdIl2CppObjectV1;
using Class = CabbirdIl2CppClassV1;
using Method = CabbirdMethodInfoV1;
using Field = CabbirdFieldInfoV1;

struct Vector3 {
    float x{}, y{}, z{};
};
static_assert(sizeof(Vector3) == 12);

enum class TargetGroup : std::uint8_t {
    Puzzle = 0,
    Chest = 1,
    Pickup = 2,
};

enum class CompletionState : std::uint8_t {
    Unknown = 0,
    Incomplete = 1,
    Complete = 2,
};

enum class TargetSource : std::uint8_t {
    Map = 0,
    Catalog = 1,
    Aoi = 2,
    Interact = 3,
};

struct Target {
    std::int32_t mapId{};
    std::int32_t worldId{};
    TargetGroup group{TargetGroup::Pickup};
    TargetSource source{TargetSource::Map};
    CompletionState completion{CompletionState::Unknown};
    std::string rawType;        // Exact runtime EWorldObjectType / AOI / Action identifier (data, not UI text)
    std::string subKey;         // Stable filter key: "type:...", "catalog:...", "aoi:...", "interact:..."
    std::string catalogCategory; // Game-localized TDWorldCollectingType name (empty if not from catalog)
    std::string catalogName;    // Game-localized TDWorldCollecting item name (empty if not from catalog)
    std::int32_t catalogTypeId{};
    std::array<double, 3> position{};
    bool classified{true};      // False for generic EWorldObjectType.Item not matched by catalog/interact
    bool livePosition{};
};

enum class ScanState : std::uint8_t {
    Idle = 0,
    Pending = 1,
    Complete = 2,
    Unavailable = 3,
};

namespace detail {

// Runtime identifiers; matched verbatim against IL2CPP metadata and never localized.
constexpr auto kWorld = "Lens.Gameplay.Modules.Azur.AzurWorld";
constexpr auto kScene = "Azur.Gameplay.World.Service.SceneService";
constexpr auto kMap = "Azur.Gameplay.World.Service.Map.MapService";
constexpr auto kLocalMap = "Azur.Gameplay.World.Service.Map.LocalMap";
constexpr auto kServerMap = "Azur.Gameplay.World.Service.Map.ServerMap";
constexpr auto kObjectType = "Lens.Gameplay.Modules.Azur.EWorldObjectType";
constexpr auto kCompleteState = "Azur.Gameplay.World.Service.Map.EObjectServerCompleteState";
constexpr auto kMapManager = "Azur.Gameplay.World.WorldMapMgr";
constexpr auto kAoi = "Lens.Gameplay.Modules.Azur.WorldAOIMgr";
constexpr auto kInteractManager = "Azur.Gameplay.World.WorldInteract.WorldInteractManager";
constexpr auto kInteract = "Azur.Gameplay.World.WorldInteract.WorldInteractObject";
constexpr auto kHost = "Azur.Gameplay.World.WorldInteract.WorldInteractHost";
constexpr auto kAction = "Azur.Gameplay.World.WorldInteract.WorldInteractActionBase";
constexpr auto kWorldEntity = "Lens.Gameplay.Modules.BigWorld.WorldEntity";
constexpr auto kIntList = "System.Collections.Generic.List<System.Int32>";

class Root final {
public:
    Root(const Runtime& runtime, Object* object)
        : api_(runtime.Functions()), handle_(object ? api_.il2cpp_gchandle_new(object, false) : nullptr) {}
    ~Root() {
        if (handle_) api_.il2cpp_gchandle_free(handle_);
    }
    Root(const Root&) = delete;
    Root& operator=(const Root&) = delete;
    Object* get() const { return handle_ ? api_.il2cpp_gchandle_get_target(handle_) : nullptr; }

private:
    const CabbirdIl2CppApiV1& api_;
    CabbirdIl2CppGCHandleV1 handle_{};
};

inline bool Invoke(const Runtime& runtime, const Method* method, Object* object, void** args, Object*& result) {
    return method && runtime.Invoke(method, object, args, &result);
}

template <class T>
bool Value(const Runtime& runtime, const Method* method, Object* object, void** args, T& value) {
    Object* result{};
    if (!Invoke(runtime, method, object, args, result) || !result) return false;
    const auto* storage = runtime.Functions().il2cpp_object_unbox(result);
    if (!storage) return false;
    std::memcpy(&value, storage, sizeof(value));
    return true;
}

inline const Method* ResolveMethod(const Runtime& runtime, Class* klass, const char* name,
                                   std::initializer_list<const char*> parameters, std::string_view returnType,
                                   bool isStatic) {
    if (!klass) return nullptr;
    const auto& api = runtime.Functions();
    const auto* method = runtime.FindMethodBySignature(klass, name, parameters);
    if (!method) return nullptr;
    if (!returnType.empty() && runtime.TypeName(api.il2cpp_method_get_return_type(method)) != returnType)
        return nullptr;
    std::uint32_t impl{};
    if (((api.il2cpp_method_get_flags(method, &impl) & 0x10u) != 0) != isStatic) return nullptr;
    return method;
}

inline const Method* Member(const Runtime& runtime, Object* object, const char* name,
                            std::initializer_list<const char*> parameters, std::string_view returnType = {}) {
    if (!object) return nullptr;
    return ResolveMethod(runtime, runtime.Functions().il2cpp_object_get_class(object), name, parameters, returnType,
                         false);
}

inline bool StructInvoke(const Runtime& runtime, const Method* method, Object* boxed, Object*& output) {
    auto* receiver = boxed ? runtime.Functions().il2cpp_object_unbox(boxed) : nullptr;
    return receiver && Invoke(runtime, method, reinterpret_cast<Object*>(receiver), nullptr, output);
}

template <class T>
bool StructValue(const Runtime& runtime, const Method* method, Object* boxed, T& output) {
    auto* receiver = boxed ? runtime.Functions().il2cpp_object_unbox(boxed) : nullptr;
    return receiver && Value(runtime, method, reinterpret_cast<Object*>(receiver), nullptr, output);
}

inline bool FieldObject(const Runtime& runtime, Object* object, const char* name, std::string_view type,
                        Object*& output) {
    if (!object) return false;
    const auto& api = runtime.Functions();
    auto* field = runtime.FindField(api.il2cpp_object_get_class(object), name);
    if (!field || runtime.TypeName(api.il2cpp_field_get_type(field)) != type ||
        (api.il2cpp_field_get_flags(field) & 0x10u) != 0)
        return false;
    api.il2cpp_field_get_value(object, field, &output);
    return true;
}

inline Object* StaticFieldObject(const Runtime& runtime, Class* klass, const char* name, std::string_view type) {
    if (!klass) return nullptr;
    const auto& api = runtime.Functions();
    auto* field = runtime.FindField(klass, name);
    if (!field || runtime.TypeName(api.il2cpp_field_get_type(field)) != type ||
        (api.il2cpp_field_get_flags(field) & 0x10u) == 0)
        return nullptr;
    Object* instance{};
    api.il2cpp_field_static_get_value(field, &instance);
    return instance;
}

inline std::string ToLowerAscii(std::string_view input) {
    std::string out(input.size(), '\0');
    for (std::size_t i = 0; i < input.size(); ++i)
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(input[i])));
    return out;
}

inline bool ContainsAny(std::string_view haystack, std::initializer_list<std::string_view> needles) {
    for (const auto needle : needles) {
        if (haystack.find(needle) != std::string_view::npos) return true;
    }
    return false;
}

inline bool ValidPosition(const Vector3& pos) {
    return std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z) && std::abs(pos.x) <= 1e6f &&
           std::abs(pos.y) <= 1e6f && std::abs(pos.z) <= 1e6f;
}

struct EnumKind {
    std::int32_t value{};
    TargetGroup group{TargetGroup::Pickup};
    std::string name;
    bool genericItem{};
};

inline bool ClassifyWorldObjectEnum(std::string_view name, TargetGroup& group, bool& genericItem) {
    genericItem = false;
    if (name.empty() || name == "value__" || name == "None" || name == "Max" || name == "Invalid") return false;
    const auto lower = ToLowerAscii(name);
    // Exclude non-exploration entities such as characters, monsters, triggers, teleports, and system objects.
    if (ContainsAny(lower, {"player", "monster", "enemy", "npc", "boss", "born", "spawn", "teleport", "transfer",
                            "portal", "waypoint", "camera", "region", "area", "zone", "effect", "sound", "audio",
                            "light", "building", "house", "home", "pet", "mount", "vehicle", "water", "weather",
                            "quest", "task", "dialog", "story", "trigger", "blocker", "wall", "barrier", "guide"})) {
        // Keep ChestEnemies explicitly even though it contains "enem".
        if (lower.find("chest") == std::string::npos) return false;
    }
    if (ContainsAny(lower, {"puzzle", "playable", "riddle", "mechanism", "organ", "turntable", "altar", "pushbox",
                            "jigsaw", "trial", "challenge"})) {
        group = TargetGroup::Puzzle;
        return true;
    }
    if (lower.find("chest") != std::string::npos) {
        group = TargetGroup::Chest;
        return true;
    }
    if (name == "Oculus" || name == "KiboEgg" || name == "BreakableItem") {
        group = TargetGroup::Pickup;
        return true;
    }
    if (name == "Item") {
        group = TargetGroup::Pickup;
        genericItem = true;
        return true;
    }
    if (ContainsAny(lower, {"oculus", "egg", "book", "astraxiom", "treasure", "relic"})) {
        group = TargetGroup::Pickup;
        return true;
    }
    return false;
}

struct CatalogEntry {
    std::int32_t collectionId{};
    std::int32_t typeId{};
    std::string category;
    std::string name;
};

// Incremental, memory-only reader for TDWorldCollectingTypeTable / TDWorldCollectingTable.
// Mirrors the safe memory-mapped table contract used by Cabbird's Collectibles plugin.
class CollectionCatalog final {
public:
    bool Bind(const Runtime& runtime) {
        auto* typeCls = runtime.FindClassAnyImage("Azur.Gameplay.Table", "TDWorldCollectingType");
        auto* colCls = runtime.FindClassAnyImage("Azur.Gameplay.Table", "TDWorldCollecting");
        auto* langCls = runtime.FindClassAnyImage("Lens.Gameplay.Modules.BigWorld.Config", "LangString");
        auto* tableMgr = runtime.FindClassAnyImage("Azur.Gameplay.Core.Table", "TableMgr");
        typeId_ = ResolveMethod(runtime, typeCls, "get_id", {}, "System.Int32", false);
        typeName_ = ResolveMethod(runtime, typeCls, "get_name", {}, "Lens.Gameplay.Modules.BigWorld.Config.LangString",
                                  false);
        typeShow_ = ResolveMethod(runtime, typeCls, "get_show", {}, "System.Int32", false);
        colId_ = ResolveMethod(runtime, colCls, "get_id", {}, "System.Int32", false);
        colType_ = ResolveMethod(runtime, colCls, "get_type", {}, "System.Int32", false);
        colName_ = ResolveMethod(runtime, colCls, "get_name", {}, "Lens.Gameplay.Modules.BigWorld.Config.LangString",
                                 false);
        colSpawners_ = ResolveMethod(runtime, colCls, "get_spawnerId", {}, kIntList, false);
        langValue_ = ResolveMethod(runtime, langCls, "get_value", {}, "System.String", false);
        tableReady_ = ResolveMethod(runtime, tableMgr, "TableLoadReady", {}, "System.Boolean", true);
        bound_ = typeId_ && typeName_ && typeShow_ && colId_ && colType_ && colName_ && colSpawners_ && langValue_ &&
                 tableReady_;
        return bound_;
    }

    bool Cancel(const CabbirdIl2CppServiceV1* service) {
        CabbirdIl2CppGCHandleV1 handles[2]{};
        std::size_t count{};
        if (enumerator_) handles[count++] = enumerator_;
        if (spawners_) handles[count++] = spawners_;
        if (count && (!service || !service->release_handles ||
                      !cabbird::sdk::Succeeded(service->release_handles(service->user, handles, count))))
            return false;
        enumerator_ = nullptr;
        spawners_ = nullptr;
        stage_ = Stage::Done;
        return true;
    }

    void Begin() {
        entries_.clear();
        types_.clear();
        readyGroups_.clear();
        absentGroups_.clear();
        stage_ = bound_ ? Stage::Types : Stage::Done;
        typesReady_ = false;
        rowsReady_ = false;
    }

    bool Pending() const { return stage_ != Stage::Done; }
    bool Ready() const { return rowsReady_; }

    const CatalogEntry* Find(std::int32_t spawner) const {
        const auto found = entries_.find(spawner);
        return found == entries_.end() ? nullptr : &found->second;
    }

    void Step(const Runtime& runtime) {
        std::uint32_t budget = 32;
        while (budget && stage_ != Stage::Done) {
            if (spawners_) {
                auto* list = runtime.Functions().il2cpp_gchandle_get_target(spawners_);
                while (budget && spawnerIndex_ < spawnerCount_) {
                    auto index = spawnerIndex_++;
                    --budget;
                    std::int32_t spawner{};
                    void* args[]{&index};
                    if (!Value(runtime, Member(runtime, list, "get_Item", {"System.Int32"}, "System.Int32"), list, args,
                               spawner)) {
                        StopTable(runtime);
                        break;
                    }
                    if (spawner > 0) AddEntry(spawner, current_);
                }
                if (spawners_ && spawnerIndex_ == spawnerCount_) Free(runtime, spawners_);
                if (!budget || spawners_) continue;
            }
            const bool typeStage = stage_ == Stage::Types;
            const auto* tableName = typeStage ? "TDWorldCollectingTypeTable" : "TDWorldCollectingTable";
            const auto* rowType =
                typeStage ? "Azur.Gameplay.Table.TDWorldCollectingType" : "Azur.Gameplay.Table.TDWorldCollecting";
            if (!enumerator_) {
                auto* table = PreparedTable(runtime, tableName);
                if (!table || !StartEnumerator(runtime, table, rowType)) {
                    StopTable(runtime);
                    continue;
                }
            }
            auto* iterator = runtime.Functions().il2cpp_gchandle_get_target(enumerator_);
            bool more{};
            if (!StructValue(runtime, move_, iterator, more)) {
                StopTable(runtime);
                continue;
            }
            if (!more) {
                if (typeStage)
                    typesReady_ = true;
                else
                    rowsReady_ = true;
                Free(runtime, enumerator_);
                stage_ = typeStage ? Stage::Collections : Stage::Done;
                continue;
            }
            --budget;
            Object* pair{};
            if (!StructInvoke(runtime, currentMethod_, runtime.Functions().il2cpp_gchandle_get_target(enumerator_),
                              pair) ||
                !pair) {
                StopTable(runtime);
                continue;
            }
            Root pairRoot(runtime, pair);
            Object* row{};
            const auto* valueMethod = Member(runtime, pairRoot.get(), "get_Value", {}, rowType);
            if (!StructInvoke(runtime, valueMethod, pairRoot.get(), row) || !row) {
                StopTable(runtime);
                continue;
            }
            Root rowRoot(runtime, row);
            if (typeStage) {
                std::int32_t id{}, show{};
                if (!StructValue(runtime, typeId_, rowRoot.get(), id) ||
                    !StructValue(runtime, typeShow_, rowRoot.get(), show)) {
                    StopTable(runtime);
                    continue;
                }
                if (show == 1) types_[id] = RowName(runtime, rowRoot.get(), typeName_);
            } else {
                CatalogEntry entry;
                if (!StructValue(runtime, colId_, rowRoot.get(), entry.collectionId) ||
                    !StructValue(runtime, colType_, rowRoot.get(), entry.typeId)) {
                    StopTable(runtime);
                    continue;
                }
                const auto category = types_.find(entry.typeId);
                if (typesReady_ && category == types_.end()) continue;
                if (category != types_.end()) entry.category = category->second;
                entry.name = RowName(runtime, rowRoot.get(), colName_);
                Object* list{};
                if (!StructInvoke(runtime, colSpawners_, rowRoot.get(), list)) {
                    StopTable(runtime);
                    continue;
                }
                if (!list) continue;
                Root listRoot(runtime, list);
                std::int32_t count{};
                if (!Value(runtime, Member(runtime, listRoot.get(), "get_Count", {}, "System.Int32"), listRoot.get(),
                           nullptr, count) ||
                    count < 0) {
                    StopTable(runtime);
                    continue;
                }
                spawners_ = runtime.Functions().il2cpp_gchandle_new(listRoot.get(), false);
                if (!spawners_) {
                    StopTable(runtime);
                    continue;
                }
                current_ = std::move(entry);
                spawnerIndex_ = 0;
                spawnerCount_ = count;
            }
        }
    }

private:
    enum class Stage { Types, Collections, Done } stage_{Stage::Done};

    void AddEntry(std::int32_t spawner, const CatalogEntry& entry) {
        const auto [found, inserted] = entries_.try_emplace(spawner, entry);
        if (inserted) return;
        auto& prev = found->second;
        if (prev.collectionId != entry.collectionId) prev.collectionId = 0;
        if (prev.typeId != entry.typeId) {
            prev.typeId = 0;
            prev.category.clear();
        }
        if (prev.category != entry.category) prev.category.clear();
        if (prev.name != entry.name) prev.name.clear();
    }

    static void Free(const Runtime& runtime, CabbirdIl2CppGCHandleV1& handle) {
        if (handle) runtime.Functions().il2cpp_gchandle_free(handle);
        handle = nullptr;
    }

    void StopTable(const Runtime& runtime) {
        Free(runtime, enumerator_);
        Free(runtime, spawners_);
        if (stage_ == Stage::Collections)
            entries_.clear();
        else
            types_.clear();
        stage_ = stage_ == Stage::Types ? Stage::Collections : Stage::Done;
    }

    static bool MappedStream(const Runtime& runtime, Object* file) {
        if (!file) return false;
        const auto& api = runtime.Functions();
        if (runtime.TypeName(api.il2cpp_class_get_type(api.il2cpp_object_get_class(file))) !=
            "Azur.Core.MMap.LittleEndianStream")
            return false;
        bool memory{};
        if (!Value(runtime, Member(runtime, file, "get_readFromMemory", {}, "System.Boolean"), file, nullptr, memory))
            return false;
        if (memory) return true;
        Object* stream{};
        if (!FieldObject(runtime, file, "m_Stream", "System.IO.Stream", stream) || !stream ||
            runtime.TypeName(api.il2cpp_class_get_type(api.il2cpp_object_get_class(stream))) !=
                "System.IO.MemoryMappedFiles.MemoryMappedViewStream")
            return false;
        auto* open = runtime.FindField(api.il2cpp_object_get_class(stream), "_isOpen");
        if (!open || runtime.TypeName(api.il2cpp_field_get_type(open)) != "System.Boolean" ||
            (api.il2cpp_field_get_flags(open) & 0x10u) != 0)
            return false;
        bool isOpen{};
        api.il2cpp_field_get_value(stream, open, &isOpen);
        return isOpen;
    }

    static bool MemoryReader(const Runtime& runtime, Object* reader) {
        if (!reader) return false;
        const auto& api = runtime.Functions();
        const auto type = runtime.TypeName(api.il2cpp_class_get_type(api.il2cpp_object_get_class(reader)));
        if (type == "Azur.Gameplay.Core.Table.DataStreamReaderXCData" ||
            type == "Azur.Gameplay.Core.Table.DataStreamReaderTxt")
            return true;
        Object* file{};
        return type == "Azur.Gameplay.Core.Table.DataStreamReaderXCMMap" &&
               FieldObject(runtime, reader, "m_File", "Azur.Core.MMap.IMMapViewStream", file) &&
               MappedStream(runtime, file);
    }

    static Object* MappedTableReader(const Runtime& runtime, Class* manager, Object* key, bool language) {
        const auto& api = runtime.Functions();
        auto* instance = StaticFieldObject(runtime, manager, "p_instance", "Azur.Gameplay.Core.Table.TableMgr");
        Object* stream{};
        if (!FieldObject(runtime, instance, "m_MMaptream", "Azur.Core.MMap.IMMapViewStream", stream) ||
            !MappedStream(runtime, stream))
            return nullptr;
        Object* languageTag{};
        if (language) {
            const auto* curLang = ResolveMethod(
                runtime, runtime.FindClassAnyImage("Lens.Gameplay.Managers.I18NManager", "I18NManager"),
                "get_CurLanguageTag", {}, "System.String", true);
            if (!Invoke(runtime, curLang, nullptr, nullptr, languageTag) || !languageTag) return nullptr;
        }
        Root langRoot(runtime, languageTag);
        Object* offset{};
        void* offsetArgs[]{key, langRoot.get()};
        const auto* lookup = ResolveMethod(runtime, manager, "GetTableOffset", {"System.String", "System.String"},
                                           "System.Int32", true);
        if (!Invoke(runtime, lookup, nullptr, offsetArgs, offset) || !offset) return nullptr;
        Root offsetRoot(runtime, offset);
        const auto* value = static_cast<const std::int32_t*>(api.il2cpp_object_unbox(offsetRoot.get()));
        if (!value || *value <= 0) return nullptr;
        auto* objectClass = runtime.FindClassAnyImage("System", "Object");
        auto* readerClass = runtime.FindClassAnyImage("Azur.Gameplay.Core.Table", "DataStreamReaderXCMMap");
        if (!objectClass || !readerClass) return nullptr;
        Root objectType(runtime, api.il2cpp_type_get_object(api.il2cpp_class_get_type(objectClass)));
        Root readerType(runtime, api.il2cpp_type_get_object(api.il2cpp_class_get_type(readerClass)));
        std::int32_t length = 2;
        Object* arguments{};
        void* arrayArgs[]{objectType.get(), &length};
        const auto* createArray = ResolveMethod(runtime, runtime.FindClassAnyImage("System", "Array"), "CreateInstance",
                                                {"System.Type", "System.Int32"}, "System.Array", true);
        if (!Invoke(runtime, createArray, nullptr, arrayArgs, arguments) || !arguments) return nullptr;
        Root argumentsRoot(runtime, arguments);
        const auto* set = Member(runtime, argumentsRoot.get(), "SetValue", {"System.Object", "System.Int32"},
                                 "System.Void");
        Object* ignored{};
        std::int32_t index = 0;
        void* first[]{stream, &index};
        if (!Invoke(runtime, set, argumentsRoot.get(), first, ignored)) return nullptr;
        index = 1;
        void* second[]{offsetRoot.get(), &index};
        if (!Invoke(runtime, set, argumentsRoot.get(), second, ignored)) return nullptr;
        const auto* create = ResolveMethod(runtime, runtime.FindClassAnyImage("System", "Activator"), "CreateInstance",
                                           {"System.Type", "System.Object[]"}, "System.Object", true);
        Object* reader{};
        void* args[]{readerType.get(), argumentsRoot.get()};
        if (!Invoke(runtime, create, nullptr, args, reader) || !reader) return nullptr;
        Root readerRoot(runtime, reader);
        return MemoryReader(runtime, readerRoot.get()) ? readerRoot.get() : nullptr;
    }

    static bool PreparedObject(const Runtime& runtime, Object* table, std::string_view keyType = "System.Int32") {
        Object *columns{}, *reader{}, *offsets{};
        if (!FieldObject(runtime, table, "m_ColOffsets", "System.Int32[]", columns) || !columns) return false;
        if (!FieldObject(runtime, table, "m_DataR", "Azur.Gameplay.Core.Table.IDataStreamReader", reader) ||
            !MemoryReader(runtime, reader))
            return false;
        bool hasIdList{};
        if (!Value(runtime, Member(runtime, reader, "get_hasIdList", {}, "System.Boolean"), reader, nullptr, hasIdList))
            return false;
        if (hasIdList) return true;
        const auto offsetType = "System.Collections.Generic.Dictionary<" + std::string(keyType) + ",System.Int32>";
        return FieldObject(runtime, table, "m_DataOffset", offsetType, offsets) && offsets != nullptr;
    }

    static bool CachedMemoryReader(const Runtime& runtime, const char* fieldName, Object* key) {
        if (!key) return false;
        auto* manager = runtime.FindClassAnyImage("Azur.Gameplay.Core.Table", "TableMgr");
        auto* cache = StaticFieldObject(
            runtime, manager, fieldName,
            "System.Collections.Generic.Dictionary<System.String,Azur.Gameplay.Core.Table.IDataStreamReader>");
        if (!cache) return false;
        Root cacheRoot(runtime, cache);
        Object* reader{};
        bool found{};
        void* args[]{key, &reader};
        const auto* lookup = Member(runtime, cacheRoot.get(), "TryGetValue",
                                    {"System.String", "Azur.Gameplay.Core.Table.IDataStreamReader&"}, "System.Boolean");
        if (!Value(runtime, lookup, cacheRoot.get(), args, found)) return false;
        if (found) return MemoryReader(runtime, reader);
        const bool language = std::strcmp(fieldName, "m_LangTableCacheDict") == 0;
        if (!language && std::strcmp(fieldName, "m_TableCacheDict") != 0) return false;
        reader = MappedTableReader(runtime, manager, key, language);
        if (!reader) return false;
        Root readerRoot(runtime, reader);
        Object* ignored{};
        void* addArgs[]{key, readerRoot.get()};
        return Invoke(runtime,
                      Member(runtime, cacheRoot.get(), "Add",
                             {"System.String", "Azur.Gameplay.Core.Table.IDataStreamReader"}, "System.Void"),
                      cacheRoot.get(), addArgs, ignored);
    }

    Object* PreparedTable(const Runtime& runtime, const char* name) {
        const auto type = std::string("Azur.Gameplay.Table.") + name;
        auto* klass = runtime.FindClassAnyImage("Azur.Gameplay.Table", name);
        if (!klass) return nullptr;
        if (auto* existing = StaticFieldObject(runtime, klass, "s_Instance", type)) {
            if (PreparedObject(runtime, existing)) return existing;
        }
        bool ready{};
        if (!Value(runtime, tableReady_, nullptr, nullptr, ready) || !ready) return nullptr;
        const auto* key =
            std::strcmp(name, "TDWorldCollectingTypeTable") == 0 ? "world_collecting_type" : "world_collecting";
        Root keyRoot(runtime, runtime.Functions().il2cpp_string_new(key));
        if (!CachedMemoryReader(runtime, "m_TableCacheDict", keyRoot.get())) return nullptr;
        const auto* get = ResolveMethod(runtime, klass, "GetInstance", {"System.Boolean"}, type, true);
        if (!get) return nullptr;
        bool force{};
        void* args[]{&force};
        Object* result{};
        if (!Invoke(runtime, get, nullptr, args, result) || !result) return nullptr;
        Root tableRoot(runtime, result);
        Object* iterator{};
        if (!Invoke(runtime, Member(runtime, tableRoot.get(), "GetEnumerator", {}), tableRoot.get(), nullptr,
                    iterator) ||
            !iterator)
            return nullptr;
        return PreparedObject(runtime, tableRoot.get()) ? tableRoot.get() : nullptr;
    }

    bool StartEnumerator(const Runtime& runtime, Object* table, std::string_view rowType) {
        Object* object{};
        if (!Invoke(runtime, Member(runtime, table, "GetEnumerator", {}), table, nullptr, object) || !object)
            return false;
        Root root(runtime, object);
        const auto currentType = "System.Collections.Generic.KeyValuePair<System.Int32," + std::string(rowType) + '>';
        move_ = Member(runtime, root.get(), "MoveNext", {}, "System.Boolean");
        currentMethod_ = Member(runtime, root.get(), "get_Current", {}, currentType);
        if (!move_ || !currentMethod_) return false;
        enumerator_ = runtime.Functions().il2cpp_gchandle_new(root.get(), false);
        return enumerator_ != nullptr;
    }

    bool LanguageReady(const Runtime& runtime, Object* group) const {
        bool ready{};
        if (!Value(runtime, tableReady_, nullptr, nullptr, ready) || !ready) return false;
        auto* manager = StaticFieldObject(runtime, runtime.FindClassAnyImage("Azur.Gameplay.Core.Table", "TableMgr"),
                                          "p_instance", "Azur.Gameplay.Core.Table.TableMgr");
        Object* tables{};
        if (!manager ||
            !FieldObject(runtime, manager, "m_LangTables",
                         "System.Collections.Generic.Dictionary<System.String,Azur.Gameplay.Table.TDLangCommonTable>",
                         tables) ||
            !tables)
            return false;
        Object* table{};
        bool found{};
        void* args[]{group, &table};
        const auto* lookup = Member(runtime, tables, "TryGetValue",
                                    {"System.String", "Azur.Gameplay.Table.TDLangCommonTable&"}, "System.Boolean");
        if (!Value(runtime, lookup, tables, args, found)) return false;
        if (!found || !table) return CachedMemoryReader(runtime, "m_LangTableCacheDict", group);
        auto* loaded = runtime.FindField(runtime.Functions().il2cpp_object_get_class(table), "m_IsLoaded");
        if (!loaded || runtime.TypeName(runtime.Functions().il2cpp_field_get_type(loaded)) != "System.Boolean" ||
            (runtime.Functions().il2cpp_field_get_flags(loaded) & 0x10u) != 0)
            return false;
        bool isLoaded{};
        runtime.Functions().il2cpp_field_get_value(table, loaded, &isLoaded);
        return (isLoaded && PreparedObject(runtime, table, "System.Int64")) ||
               CachedMemoryReader(runtime, "m_LangTableCacheDict", group);
    }

    std::string RowName(const Runtime& runtime, Object* row, const Method* getter) {
        Object* lang{};
        if (!StructInvoke(runtime, getter, row, lang) || !lang) return {};
        Root root(runtime, lang);
        Object* group{};
        if (!FieldObject(runtime, root.get(), "group", "System.String", group) || !group) return {};
        const auto name = runtime.ReadString(group, 256);
        if (!name || (!readyGroups_.contains(*name) && (absentGroups_.contains(*name) || !LanguageReady(runtime, group)))) {
            if (name) absentGroups_.insert(*name);
            return {};
        }
        readyGroups_.insert(*name);
        Object* text{};
        if (!Invoke(runtime, langValue_, root.get(), nullptr, text) || !text) return {};
        const auto value = runtime.ReadString(text, 1024);
        return value ? *value : std::string{};
    }

    bool bound_{};
    const Method *typeId_{}, *typeName_{}, *typeShow_{};
    const Method *colId_{}, *colType_{}, *colName_{}, *colSpawners_{};
    const Method *langValue_{}, *tableReady_{};
    const Method *move_{}, *currentMethod_{};
    CabbirdIl2CppGCHandleV1 enumerator_{}, spawners_{};
    CatalogEntry current_;
    std::int32_t spawnerIndex_{}, spawnerCount_{};
    std::unordered_map<std::int32_t, CatalogEntry> entries_;
    std::unordered_map<std::int32_t, std::string> types_;
    std::unordered_set<std::string> readyGroups_, absentGroups_;
    bool typesReady_{}, rowsReady_{};
};

} // namespace detail

class WorldScanner final {
public:
    bool Ready() const noexcept { return ready_; }
    std::int32_t ScannedWorldId() const noexcept { return worldId_; }
    std::string_view LastError() const noexcept { return error_; }

    bool Cancel(const CabbirdIl2CppServiceV1* service) {
        bool ok = catalog_.Cancel(service);
        if (currentIdList_) {
            if (service && service->release_handles &&
                cabbird::sdk::Succeeded(service->release_handles(service->user, &currentIdList_, 1)))
                currentIdList_ = nullptr;
            else
                ok = false;
        }
        stage_ = Stage::Idle;
        return ok;
    }

    bool Resolve(const Runtime& runtime) {
        if (ready_) return true;
        error_.clear();
        const auto& api = runtime.Functions();

        auto* worldCls = runtime.FindClassAnyImage("Lens.Gameplay.Modules.Azur", "AzurWorld");
        auto* mapCls = runtime.FindClassAnyImage("Azur.Gameplay.World.Service.Map", "MapService");
        auto* localCls = runtime.FindClassAnyImage("Azur.Gameplay.World.Service.Map", "LocalMap");
        auto* serverCls = runtime.FindClassAnyImage("Azur.Gameplay.World.Service.Map", "ServerMap");
        auto* mapMgrCls = runtime.FindClassAnyImage("Azur.Gameplay.World", "WorldMapMgr");
        auto* aoiCls = runtime.FindClassAnyImage("Lens.Gameplay.Modules.Azur", "WorldAOIMgr");
        auto* interactCls = runtime.FindClassAnyImage("Azur.Gameplay.World.WorldInteract", "WorldInteractObject");
        auto* hostCls = runtime.FindClassAnyImage("Azur.Gameplay.World.WorldInteract", "WorldInteractHost");
        auto* entityCls = runtime.FindClassAnyImage("Lens.Gameplay.Modules.BigWorld", "WorldEntity");
        auto* mapTableCls = runtime.FindClassAnyImage("Azur.Gameplay.Table", "TDWorldmapTable");
        auto* mapRowCls = runtime.FindClassAnyImage("Azur.Gameplay.Table", "TDWorldmap");
        auto* sceneCls = runtime.FindClassAnyImage("Azur.Gameplay.World.Service", "SceneService");

        worldInstance_ = detail::ResolveMethod(runtime, worldCls, "get_Instance", {}, detail::kWorld, true);
        worldIdMethod_ = detail::ResolveMethod(runtime, worldCls, "get_CurWorldId", {}, "System.Int32", false);
        sceneService_ = detail::ResolveMethod(runtime, worldCls, "get_service", {}, detail::kScene, true);
        mapManager_ = detail::ResolveMethod(runtime, worldCls, "get_WorldMapMgr", {}, detail::kMapManager, true);
        interactManager_ =
            detail::ResolveMethod(runtime, worldCls, "get_InteractMgr", {}, detail::kInteractManager, true);
        aoiGetter_ = detail::ResolveMethod(runtime, worldCls, "get_AOI", {}, detail::kAoi, true);
        updateAoi_ = detail::ResolveMethod(runtime, aoiCls, "UpdateAOI", {"UnityEngine.Vector3"}, "System.Void", false);
        scenePrepared_ = detail::ResolveMethod(runtime, mapCls, "get_IsScenePrepared", {}, "System.Boolean", false);
        objectsByType_ =
            detail::ResolveMethod(runtime, localCls, "GetObjectsIdByType", {detail::kObjectType}, detail::kIntList, false);
        createPosition_ = detail::ResolveMethod(runtime, mapMgrCls, "GetWorldMapCreatePos",
                                                {"System.Int32", "UnityEngine.Vector3&"}, "System.Boolean", false);
        completionMethod_ = detail::ResolveMethod(runtime, serverCls, "GetObjectServerCompleteState", {"System.Int32"},
                                                  detail::kCompleteState, false);

        if (!worldInstance_ || !worldIdMethod_ || !sceneService_ || !mapManager_ || !scenePrepared_ ||
            !objectsByType_ || !createPosition_ || !completionMethod_) {
            error_ = "Core world map runtime methods unavailable";
            return false;
        }

        // Optional enrichment methods (catalog, AOI puzzles, loaded interactions).
        mapRow_ = detail::ResolveMethod(runtime, mapTableCls, "GetData", {"System.Int32", "System.Int32"},
                                        "Azur.Gameplay.Table.TDWorldmap", true);
        mapSpawner_ = detail::ResolveMethod(runtime, mapRowCls, "get_spawnerId", {}, "System.Int32", false);
        interactHost_ = detail::ResolveMethod(runtime, interactCls, "get_Host", {}, detail::kHost, false);
        interactAction_ = detail::ResolveMethod(runtime, interactCls, "GetAction", {}, detail::kAction, false);
        interactPos_ = detail::ResolveMethod(runtime, interactCls, "GetWorldPosition", {}, "UnityEngine.Vector3", false);
        hostEntity_ = detail::ResolveMethod(runtime, hostCls, "GetWorldEntity", {}, detail::kWorldEntity, false);
        entityGuid_ = detail::ResolveMethod(runtime, entityCls, "GetWorldGuid", {}, "System.Int32", false);

        mapField_ = sceneCls ? runtime.FindField(sceneCls, "map") : nullptr;
        localField_ = mapCls ? runtime.FindField(mapCls, "m_Local") : nullptr;
        serverField_ = mapCls ? runtime.FindField(mapCls, "m_Server") : nullptr;
        if (!mapField_ || !localField_ || !serverField_ ||
            runtime.TypeName(api.il2cpp_field_get_type(mapField_)) != detail::kMap ||
            runtime.TypeName(api.il2cpp_field_get_type(localField_)) != detail::kLocalMap ||
            runtime.TypeName(api.il2cpp_field_get_type(serverField_)) != detail::kServerMap) {
            error_ = "Map service fields unavailable";
            return false;
        }

        // Completion state literals.
        auto* completeCls = runtime.FindClassAnyImage("Azur.Gameplay.World.Service.Map", "EObjectServerCompleteState");
        auto* completeField = completeCls ? runtime.FindField(completeCls, "Complete") : nullptr;
        auto* incompleteField = completeCls ? runtime.FindField(completeCls, "UnComplete") : nullptr;
        if (!completeField || !incompleteField || (api.il2cpp_field_get_flags(completeField) & 0x40u) == 0 ||
            (api.il2cpp_field_get_flags(incompleteField) & 0x40u) == 0) {
            error_ = "EObjectServerCompleteState literals unavailable";
            return false;
        }
        api.il2cpp_field_static_get_value(completeField, &completeValue_);
        api.il2cpp_field_static_get_value(incompleteField, &incompleteValue_);

        // Dynamically enumerate all EWorldObjectType enum literals via System.Enum.GetNames.
        auto* kindCls = runtime.FindClassAnyImage("Lens.Gameplay.Modules.Azur", "EWorldObjectType");
        if (!kindCls) {
            error_ = "EWorldObjectType enum unavailable";
            return false;
        }
        enumKinds_.clear();
        std::unordered_set<std::string> addedNames;
        auto tryAddEnumName = [&](const std::string& name) {
            if (name.empty() || !addedNames.insert(name).second) return;
            TargetGroup group{};
            bool genericItem{};
            if (!detail::ClassifyWorldObjectEnum(name, group, genericItem)) return;
            auto* field = runtime.FindField(kindCls, name.c_str());
            if (!field || (api.il2cpp_field_get_flags(field) & 0x40u) == 0 ||
                runtime.TypeName(api.il2cpp_field_get_type(field)) != detail::kObjectType)
                return;
            std::int32_t value{};
            api.il2cpp_field_static_get_value(field, &value);
            enumKinds_.push_back({value, group, name, genericItem});
        };

        auto* enumCls = runtime.FindClassAnyImage("System", "Enum");
        const auto* getNames =
            detail::ResolveMethod(runtime, enumCls, "GetNames", {"System.Type"}, "System.String[]", true);
        if (getNames && api.il2cpp_type_get_object && api.il2cpp_array_length && api.il2cpp_array_object_header_size) {
            detail::Root enumTypeObj(runtime, api.il2cpp_type_get_object(api.il2cpp_class_get_type(kindCls)));
            Object* namesArray{};
            void* args[]{enumTypeObj.get()};
            if (enumTypeObj.get() && detail::Invoke(runtime, getNames, nullptr, args, namesArray) && namesArray) {
                detail::Root arrayRoot(runtime, namesArray);
                const auto len = std::min<std::uint32_t>(api.il2cpp_array_length(arrayRoot.get()), 2048u);
                const auto* base = reinterpret_cast<const std::uint8_t*>(arrayRoot.get()) +
                                   api.il2cpp_array_object_header_size();
                for (std::uint32_t i = 0; i < len; ++i) {
                    Object* strObj{};
                    std::memcpy(&strObj, base + static_cast<std::size_t>(i) * sizeof(Object*), sizeof(strObj));
                    if (!strObj) continue;
                    if (const auto text = runtime.ReadString(strObj, 128)) tryAddEnumName(*text);
                }
            }
        }
        // Known baseline literals in case reflection names are unavailable.
        for (const char* fallback : {"Chest", "ChestWooden", "ChestSilver", "ChestIron", "ChestGold", "ChestEnemies",
                                     "PuzzleChestItem", "PlayableBreakableItem", "Item", "BreakableItem", "Oculus",
                                     "KiboEgg"}) {
            tryAddEnumName(fallback);
        }
        if (enumKinds_.empty()) {
            error_ = "No exploration EWorldObjectType literals found";
            return false;
        }

        playableAoiCls_ = runtime.FindClassAnyImage("Lens.Gameplay.Modules.Azur", "AOIItemPlayable");
        playableObjAoiCls_ = runtime.FindClassAnyImage("Lens.Gameplay.Modules.Azur", "AOIItem_PlayableObject");
        catalog_.Bind(runtime);

        ready_ = true;
        return true;
    }

    bool BeginScan(const Runtime& runtime) {
        if (!ready_ && !Resolve(runtime)) return false;
        Object *world{}, *map{}, *local{}, *manager{};
        if (!WorldState(runtime, world, map, local, manager)) return false;
        std::int32_t worldId{};
        if (!detail::Value(runtime, worldIdMethod_, world, nullptr, worldId) || worldId <= 0) {
            error_ = "Current world ID unavailable";
            return false;
        }
        FreeCurrentList(runtime);
        worldId_ = worldId;
        scannedMap_ = reinterpret_cast<std::uintptr_t>(map);
        scannedLocal_ = reinterpret_cast<std::uintptr_t>(local);
        seen_.clear();
        targets_.clear();
        kindIndex_ = 0;
        itemIndex_ = 0;
        itemCount_ = 0;
        catalog_.Begin();
        stage_ = catalog_.Pending() ? Stage::Catalog : Stage::MapObjects;
        error_.clear();
        return true;
    }

    ScanState Step(const Runtime& runtime, std::vector<Target>& output) {
        if (stage_ == Stage::Idle) return ScanState::Idle;
        Object *world{}, *map{}, *local{}, *manager{};
        if (!WorldState(runtime, world, map, local, manager)) {
            FreeCurrentList(runtime);
            stage_ = Stage::Idle;
            return ScanState::Unavailable;
        }
        std::int32_t currentWorld{};
        if (!detail::Value(runtime, worldIdMethod_, world, nullptr, currentWorld) || currentWorld != worldId_) {
            FreeCurrentList(runtime);
            stage_ = Stage::Idle;
            error_ = "Map changed during scan";
            return ScanState::Unavailable;
        }

        if (stage_ == Stage::Catalog) {
            catalog_.Step(runtime);
            if (!catalog_.Pending()) stage_ = Stage::MapObjects;
            return ScanState::Pending;
        }

        if (stage_ == Stage::MapObjects) {
            std::uint32_t budget = 48;
            while (kindIndex_ < enumKinds_.size() && budget) {
                const auto& kind = enumKinds_[kindIndex_];
                if (!currentIdList_) {
                    auto enumVal = kind.value;
                    void* args[]{&enumVal};
                    Object* list{};
                    if (!detail::Invoke(runtime, objectsByType_, local, args, list) || !list) {
                        ++kindIndex_;
                        itemIndex_ = 0;
                        itemCount_ = 0;
                        continue;
                    }
                    detail::Root listRoot(runtime, list);
                    std::int32_t count{};
                    if (!detail::Value(runtime, detail::Member(runtime, listRoot.get(), "get_Count", {}, "System.Int32"),
                                       listRoot.get(), nullptr, count) ||
                        count <= 0) {
                        ++kindIndex_;
                        itemIndex_ = 0;
                        itemCount_ = 0;
                        continue;
                    }
                    currentIdList_ = runtime.Functions().il2cpp_gchandle_new(listRoot.get(), false);
                    currentGetItem_ = detail::Member(runtime, listRoot.get(), "get_Item", {"System.Int32"}, "System.Int32");
                    if (!currentIdList_ || !currentGetItem_) {
                        FreeCurrentList(runtime);
                        ++kindIndex_;
                        continue;
                    }
                    itemIndex_ = 0;
                    itemCount_ = count;
                }

                auto* listObj = runtime.Functions().il2cpp_gchandle_get_target(currentIdList_);
                while (itemIndex_ < itemCount_ && budget) {
                    auto idx = itemIndex_++;
                    --budget;
                    std::int32_t id{};
                    void* idxArgs[]{&idx};
                    if (!detail::Value(runtime, currentGetItem_, listObj, idxArgs, id) || id <= 0) continue;
                    if (seen_.contains(id)) continue;

                    Vector3 pos{};
                    bool foundPos{};
                    void* posArgs[]{&id, &pos};
                    if (!detail::Value(runtime, createPosition_, manager, posArgs, foundPos) || !foundPos ||
                        !detail::ValidPosition(pos))
                        continue;

                    Target target;
                    target.mapId = id;
                    target.worldId = worldId_;
                    target.group = kind.group;
                    target.source = TargetSource::Map;
                    target.rawType = kind.name;
                    target.subKey = "type:" + kind.name;
                    target.position = {pos.x, pos.y, pos.z};
                    target.classified = !kind.genericItem;
                    target.completion = QueryCompletionInternal(runtime, map, id);

                    // Enrich pickups (and any catalog-backed object) with official TDWorldCollecting metadata.
                    if (target.group == TargetGroup::Pickup && mapRow_ && mapSpawner_) {
                        auto idArg = id;
                        auto worldArg = worldId_;
                        void* rowArgs[]{&idArg, &worldArg};
                        Object* row{};
                        if (detail::Invoke(runtime, mapRow_, nullptr, rowArgs, row) && row) {
                            detail::Root rowRoot(runtime, row);
                            std::int32_t spawner{};
                            if (detail::StructValue(runtime, mapSpawner_, rowRoot.get(), spawner) && spawner > 0) {
                                if (const auto* entry = catalog_.Find(spawner)) {
                                    target.source = TargetSource::Catalog;
                                    target.classified = true;
                                    target.catalogTypeId = entry->typeId;
                                    target.catalogCategory = entry->category;
                                    target.catalogName = entry->name;
                                    if (entry->typeId > 0)
                                        target.subKey = "catalog:" + std::to_string(entry->typeId);
                                }
                            }
                        }
                    }

                    seen_[id] = targets_.size();
                    targets_.push_back(std::move(target));
                }

                if (itemIndex_ >= itemCount_) {
                    FreeCurrentList(runtime);
                    ++kindIndex_;
                    itemIndex_ = 0;
                    itemCount_ = 0;
                }
            }
            if (kindIndex_ >= enumKinds_.size()) stage_ = Stage::AoiPuzzles;
            return ScanState::Pending;
        }

        if (stage_ == Stage::AoiPuzzles) {
            ScanAoiPuzzles(runtime, map);
            stage_ = Stage::LoadedInteracts;
            return ScanState::Pending;
        }

        if (stage_ == Stage::LoadedInteracts) {
            ScanLoadedInteractions(runtime, map);
            stage_ = Stage::Idle;
            output = std::move(targets_);
            targets_.clear();
            seen_.clear();
            return ScanState::Complete;
        }

        return ScanState::Idle;
    }

    CompletionState QueryCompletion(const Runtime& runtime, std::int32_t mapId, std::int32_t expectedWorldId) const {
        if (!ready_ || mapId <= 0) return CompletionState::Unknown;
        Object *world{}, *map{}, *local{}, *manager{};
        if (!WorldState(runtime, world, map, local, manager)) return CompletionState::Unknown;
        std::int32_t currentWorld{};
        if (!detail::Value(runtime, worldIdMethod_, world, nullptr, currentWorld) || currentWorld != expectedWorldId)
            return CompletionState::Unknown;
        return QueryCompletionInternal(runtime, map, mapId);
    }

    bool IsCurrentWorld(const Runtime& runtime, std::int32_t expectedWorldId) const {
        if (!ready_ || expectedWorldId <= 0) return false;
        Object *world{}, *map{}, *local{}, *manager{};
        if (!WorldState(runtime, world, map, local, manager)) return false;
        std::int32_t currentWorld{};
        return detail::Value(runtime, worldIdMethod_, world, nullptr, currentWorld) && currentWorld == expectedWorldId &&
               reinterpret_cast<std::uintptr_t>(map) == scannedMap_ &&
               reinterpret_cast<std::uintptr_t>(local) == scannedLocal_;
    }

    bool RefreshAoi(const Runtime& runtime, const std::array<double, 3>& pos) const {
        if (!ready_ || !aoiGetter_ || !updateAoi_) return false;
        Object *aoi{}, *ignored{};
        if (!detail::Invoke(runtime, aoiGetter_, nullptr, nullptr, aoi) || !aoi) return false;
        Vector3 v{static_cast<float>(pos[0]), static_cast<float>(pos[1]), static_cast<float>(pos[2])};
        void* args[]{&v};
        return detail::Invoke(runtime, updateAoi_, aoi, args, ignored);
    }

private:
    enum class Stage { Idle, Catalog, MapObjects, AoiPuzzles, LoadedInteracts } stage_{Stage::Idle};

    void FreeCurrentList(const Runtime& runtime) {
        if (currentIdList_) {
            runtime.Functions().il2cpp_gchandle_free(currentIdList_);
            currentIdList_ = nullptr;
        }
        currentGetItem_ = nullptr;
    }

    bool WorldState(const Runtime& runtime, Object*& world, Object*& map, Object*& local, Object*& manager) const {
        const auto& api = runtime.Functions();
        if (!detail::Invoke(runtime, worldInstance_, nullptr, nullptr, world) || !world) return false;
        Object* scene{};
        if (!detail::Invoke(runtime, sceneService_, nullptr, nullptr, scene) || !scene) return false;
        api.il2cpp_field_get_value(scene, mapField_, &map);
        if (!map) return false;
        bool prepared{};
        if (!detail::Value(runtime, scenePrepared_, map, nullptr, prepared) || !prepared) return false;
        api.il2cpp_field_get_value(map, localField_, &local);
        if (!local) return false;
        if (!detail::Invoke(runtime, mapManager_, nullptr, nullptr, manager) || !manager) return false;
        return true;
    }

    CompletionState QueryCompletionInternal(const Runtime& runtime, Object* map, std::int32_t id) const {
        Object* server{};
        runtime.Functions().il2cpp_field_get_value(map, serverField_, &server);
        if (!server) return CompletionState::Unknown;
        std::int32_t state{};
        void* args[]{&id};
        if (!detail::Value(runtime, completionMethod_, server, args, state)) return CompletionState::Unknown;
        if (state == completeValue_) return CompletionState::Complete;
        if (state == incompleteValue_) return CompletionState::Incomplete;
        return CompletionState::Unknown;
    }

    void ScanAoiPuzzles(const Runtime& runtime, Object* map) {
        if (!aoiGetter_ || (!playableAoiCls_ && !playableObjAoiCls_)) return;
        Object* aoi{};
        if (!detail::Invoke(runtime, aoiGetter_, nullptr, nullptr, aoi) || !aoi) return;
        detail::Root aoiRoot(runtime, aoi);
        Object* dict{};
        if (!detail::FieldObject(
                runtime, aoiRoot.get(), "m_RangeCheckDict",
                "System.Collections.Concurrent.ConcurrentDictionary<System.Int32,Lens.Gameplay.Modules.Azur.AOIItemBase>",
                dict) ||
            !dict)
            return;
        detail::Root dictRoot(runtime, dict);
        auto* dictCls = runtime.Functions().il2cpp_object_get_class(dictRoot.get());
        const auto* getValues = runtime.FindMethod(dictCls, "get_Values", 0);
        if (!getValues) return;
        Object* values{};
        if (!detail::Invoke(runtime, getValues, dictRoot.get(), nullptr, values) || !values) return;
        detail::Root valuesRoot(runtime, values);
        std::int32_t count{};
        if (!detail::Value(runtime, detail::Member(runtime, valuesRoot.get(), "get_Count", {}, "System.Int32"),
                           valuesRoot.get(), nullptr, count) ||
            count <= 0)
            return;
        const auto* getItem = detail::Member(runtime, valuesRoot.get(), "get_Item", {"System.Int32"});
        if (!getItem) return;
        const auto& api = runtime.Functions();
        const std::int32_t limit = std::min<std::int32_t>(count, 8192);
        for (std::int32_t i = 0; i < limit; ++i) {
            auto idx = i;
            void* args[]{&idx};
            Object* item{};
            if (!detail::Invoke(runtime, getItem, valuesRoot.get(), args, item) || !item) continue;
            auto* cls = api.il2cpp_object_get_class(item);
            if (cls != playableAoiCls_ && cls != playableObjAoiCls_) continue;
            std::int32_t sid{};
            Vector3 pos{};
            if (!detail::Value(runtime, detail::Member(runtime, item, "GetSID", {}, "System.Int32"), item, nullptr,
                               sid) ||
                sid <= 0)
                continue;
            if (!detail::Value(runtime, detail::Member(runtime, item, "GetPos", {}, "UnityEngine.Vector3"), item,
                               nullptr, pos) ||
                !detail::ValidPosition(pos))
                continue;

            if (const auto found = seen_.find(sid); found != seen_.end()) {
                auto& existing = targets_[found->second];
                existing.position = {pos.x, pos.y, pos.z};
                existing.livePosition = true;
                continue;
            }
            Target target;
            target.mapId = sid;
            target.worldId = worldId_;
            target.group = TargetGroup::Puzzle;
            target.source = TargetSource::Aoi;
            target.rawType = cls == playableAoiCls_ ? "AOIItemPlayable" : "AOIItem_PlayableObject";
            target.subKey = "aoi:" + target.rawType;
            target.position = {pos.x, pos.y, pos.z};
            target.livePosition = true;
            target.classified = true;
            target.completion = QueryCompletionInternal(runtime, map, sid);
            seen_[sid] = targets_.size();
            targets_.push_back(std::move(target));
        }
    }

    void ScanLoadedInteractions(const Runtime& runtime, Object* map) {
        if (!interactManager_ || !interactHost_ || !interactAction_ || !interactPos_ || !hostEntity_ || !entityGuid_)
            return;
        Object* mgr{};
        if (!detail::Invoke(runtime, interactManager_, nullptr, nullptr, mgr) || !mgr) return;
        detail::Root mgrRoot(runtime, mgr);
        Object* dict{};
        if (!detail::FieldObject(
                runtime, mgrRoot.get(), "m_AllWorldInteracts",
                "System.Collections.Generic.Dictionary<System.Int32,Azur.Gameplay.World.WorldInteract.WorldInteractObject>",
                dict) ||
            !dict)
            return;
        detail::Root dictRoot(runtime, dict);
        auto* dictCls = runtime.Functions().il2cpp_object_get_class(dictRoot.get());
        const auto* getValues = runtime.FindMethod(dictCls, "get_Values", 0);
        if (!getValues) return;
        Object* values{};
        if (!detail::Invoke(runtime, getValues, dictRoot.get(), nullptr, values) || !values) return;
        detail::Root valuesRoot(runtime, values);
        auto* valuesCls = runtime.Functions().il2cpp_object_get_class(valuesRoot.get());
        const auto* getEnum = runtime.FindMethod(valuesCls, "GetEnumerator", 0);
        if (!getEnum) return;
        Object* enumerator{};
        if (!detail::Invoke(runtime, getEnum, valuesRoot.get(), nullptr, enumerator) || !enumerator) return;
        detail::Root enumRoot(runtime, enumerator);
        auto* enumCls = runtime.Functions().il2cpp_object_get_class(enumRoot.get());
        const auto* moveNext = detail::ResolveMethod(runtime, enumCls, "MoveNext", {}, "System.Boolean", false);
        const auto* current = detail::ResolveMethod(runtime, enumCls, "get_Current", {}, detail::kInteract, false);
        if (!moveNext || !current) return;
        const auto& api = runtime.Functions();
        const auto* parent = api.il2cpp_class_get_parent(enumCls);
        const bool isValueType =
            parent && runtime.TypeName(api.il2cpp_class_get_type(const_cast<Class*>(parent))) == "System.ValueType";
        auto receiver = [&]() -> Object* {
            return isValueType ? reinterpret_cast<Object*>(api.il2cpp_object_unbox(enumRoot.get())) : enumRoot.get();
        };

        std::uint32_t visited = 0;
        bool hasMore{};
        while (visited < 4096 && detail::Value(runtime, moveNext, receiver(), nullptr, hasMore) && hasMore) {
            ++visited;
            Object* obj{};
            if (!detail::Invoke(runtime, current, receiver(), nullptr, obj) || !obj) continue;
            Object* action{};
            if (!detail::Invoke(runtime, interactAction_, obj, nullptr, action) || !action) continue;
            const auto actionName =
                runtime.TypeName(api.il2cpp_class_get_type(api.il2cpp_object_get_class(action)));
            const auto dot = actionName.rfind('.');
            const auto shortAction = dot == std::string::npos ? actionName : actionName.substr(dot + 1);

            TargetGroup group{};
            bool recognized = false;
            if (shortAction == "PickUpBookAction" || shortAction == "PickupAstraxiomAction") {
                group = TargetGroup::Pickup;
                recognized = true;
            } else if (shortAction == "DirectSendMessageAction" || shortAction == "SetWorldObjComplete" ||
                       shortAction.ends_with("ChestAction") || shortAction.ends_with("ChestEnemyAction")) {
                if (shortAction != "ChestTipsAction") {
                    group = TargetGroup::Chest;
                    recognized = true;
                }
            } else if (shortAction == "RepairWorldItemAction" || shortAction == "ChangeUnitStateAction") {
                group = TargetGroup::Puzzle;
                recognized = true;
            }
            if (!recognized) continue;

            Object* host{};
            Object* entity{};
            std::int32_t id{};
            if (!detail::Invoke(runtime, interactHost_, obj, nullptr, host) || !host) continue;
            if (!detail::Invoke(runtime, hostEntity_, host, nullptr, entity) || !entity) continue;
            if (!detail::Value(runtime, entityGuid_, entity, nullptr, id) || id <= 0) continue;

            Vector3 pos{};
            if (!detail::Value(runtime, interactPos_, obj, nullptr, pos) || !detail::ValidPosition(pos)) continue;

            if (const auto found = seen_.find(id); found != seen_.end()) {
                auto& existing = targets_[found->second];
                existing.position = {pos.x, pos.y, pos.z};
                existing.livePosition = true;
                if (!existing.classified && group == TargetGroup::Pickup) {
                    existing.classified = true;
                    existing.source = TargetSource::Interact;
                    existing.rawType = shortAction;
                    existing.subKey = "interact:" + shortAction;
                }
                continue;
            }

            Target target;
            target.mapId = id;
            target.worldId = worldId_;
            target.group = group;
            target.source = TargetSource::Interact;
            target.rawType = shortAction;
            target.subKey = "interact:" + shortAction;
            target.position = {pos.x, pos.y, pos.z};
            target.livePosition = true;
            target.classified = true;
            target.completion = QueryCompletionInternal(runtime, map, id);
            seen_[id] = targets_.size();
            targets_.push_back(std::move(target));
        }
    }

    bool ready_{};
    std::string error_;
    std::int32_t worldId_{};
    std::uintptr_t scannedMap_{}, scannedLocal_{};

    const Method *worldInstance_{}, *worldIdMethod_{}, *sceneService_{}, *mapManager_{}, *interactManager_{};
    const Method *aoiGetter_{}, *updateAoi_{}, *scenePrepared_{}, *objectsByType_{}, *createPosition_{};
    const Method *completionMethod_{}, *mapRow_{}, *mapSpawner_{};
    const Method *interactHost_{}, *interactAction_{}, *interactPos_{}, *hostEntity_{}, *entityGuid_{};
    Field *mapField_{}, *localField_{}, *serverField_{};
    Class *playableAoiCls_{}, *playableObjAoiCls_{};
    std::int32_t completeValue_{}, incompleteValue_{};

    std::vector<detail::EnumKind> enumKinds_;
    detail::CollectionCatalog catalog_;

    std::size_t kindIndex_{};
    std::int32_t itemIndex_{}, itemCount_{};
    CabbirdIl2CppGCHandleV1 currentIdList_{};
    const Method* currentGetItem_{};
    std::unordered_map<std::int32_t, std::size_t> seen_;
    std::vector<Target> targets_;
};

} // namespace world_explorer
