#include <windows.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "fh2mod.h"

void installCarPreviews(const FH2ModApi*, FH2Mod*, unsigned char*, bool);
void installPreviewPrompts(const FH2ModApi*, FH2Mod*, bool);

namespace {
constexpr std::uintptr_t kParseModelRva = 0x13F1D70;
constexpr std::uintptr_t kApplyRenderModeRva = 0xF908D0;
constexpr std::uintptr_t kReadAutovistaRva = 0x130AAE0;
constexpr std::uintptr_t kAutovistaControlVtableRva = 0x2EB9C38;
constexpr std::uintptr_t kReadSceneModelRva = 0x11ADEE0;
constexpr std::uintptr_t kReadSceneRva = 0x11AECB0;
constexpr std::uintptr_t kCarMediaNamesRva = 0x354F5B0;
constexpr std::uintptr_t kCarMediaLookupReferenceRva = 0xF61E31;
constexpr unsigned char kCarMediaLookupCode[] = {
    0x4C, 0x8B, 0x05, 0x78, 0xD7, 0x5E, 0x02, 0x49, 0x8B, 0x40, 0x08,
    0x49, 0x8B, 0xC8, 0x44, 0x38, 0x70, 0x19
};
constexpr unsigned char kReadSceneCode[] = {
    0x48, 0x8B, 0xC4, 0x48, 0x89, 0x50, 0x10, 0x48, 0x89, 0x48, 0x08
};
constexpr unsigned char kReadSceneModelCode[] = {
    0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8B, 0xEC
};
constexpr unsigned char kParseModelCode[] = {
    0x4C, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55
};
constexpr unsigned char kApplyRenderModeCode[] = {
    0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8B, 0xEC
};
constexpr unsigned char kReadAutovistaCode[] = {
    0x48, 0x8B, 0x02, 0x4C, 0x8B, 0xCA, 0x48, 0x8D, 0x51, 0x08
};
constexpr std::uint16_t kShowroom = 1;
constexpr std::uint16_t kLod0 = 2;
constexpr std::string_view kCarsRoot = "game:\\media\\cars\\";
constexpr std::string_view kShowroomSuffix = "__slod.modelbin";
constexpr std::string_view kViperScene = "game:\\media\\cars\\vip_viper_13\\scene\\";
constexpr std::string_view kEnzoEngine = "game:\\media\\cars\\fer_enzo_02\\scene\\exterior\\engine\\engine_a.modelbin";

#include "ReviewedParts.h"

using ParseModel = bool (*)(void*, void*, const void*);
using ApplyRenderMode = void (*)(void*);
using ReadControl = std::uintptr_t (*)(void*, void*);
using ReadSceneModel = std::uintptr_t (*)(void*, void*, void*);
ParseModel originalParseModel = nullptr;
ApplyRenderMode originalApplyRenderMode = nullptr;
ReadControl originalReadControl = nullptr;
ReadSceneModel originalReadSceneModel = nullptr;
ReadSceneModel originalReadScene = nullptr;
const void* autovistaControlVtable = nullptr;
const FH2ModApi* platform = nullptr;
FH2Mod* mod = nullptr;
std::atomic<bool> debugLog{false};
bool autoshowPreview = true;
std::wstring settingsPath;
std::mutex summaryMutex;
std::unordered_set<std::string> loggedCars;
std::atomic<unsigned> modelMessages{0};
std::atomic<unsigned> controlMessages{0};
std::atomic<unsigned> sceneMessages{0};
std::mutex pairedPartMutex;
std::unordered_set<std::string> pairedPartAssets;
std::unordered_set<std::string> excludedPackCars;
std::unordered_set<int> excludedCarIds;
const unsigned char* const* carMediaNames = nullptr;
constexpr wchar_t kInclusionFile[] = L"FH2_AutovistaLayer_include.txt";

std::string lowerAscii(std::string name) {
    for (char& c : name) {
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    }
    return name;
}

std::string_view trim(std::string_view line) {
    const auto start = line.find_first_not_of(" \t\r");
    if (start == std::string_view::npos)
        return {};
    return line.substr(start, line.find_last_not_of(" \t\r") - start + 1);
}

bool parseCarId(std::string_view text, unsigned& id) {
    text = trim(text);
    if (text.empty())
        return false;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, id);
    return result.ec == std::errc{} && result.ptr == end && id != 0;
}

void loadPackPolicy(const std::filesystem::path& gameDir) {
    namespace fs = std::filesystem;
    const auto mods = gameDir / L"fh2-mods";
    const auto list = mods / kInclusionFile;
    // CREATE_NEW preserves the player's file, including an intentionally empty list.
    const HANDLE file = CreateFileW(list.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                    nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        constexpr char instructions[] =
            "# Enter a pack car ID to enable AutovistaLayer, or -ID to exclude any car.\r\n"
            "# Exclusions win. Restart FH2 after editing.\r\n";
        DWORD written = 0;
        const auto size = static_cast<DWORD>(sizeof instructions - 1);
        if (!WriteFile(file, instructions, size, &written, nullptr) || written != size)
            platform->log(mod, "Could not write instructions to the car pack inclusion list.");
        CloseHandle(file);
    } else if (GetLastError() != ERROR_FILE_EXISTS) {
        platform->log(mod, "Could not create the car pack inclusion list.");
    }

    std::unordered_set<unsigned> includedIds;
    std::ifstream inclusion(list);
    for (std::string line; std::getline(inclusion, line);) {
        if (line.rfind("\xEF\xBB\xBF", 0) == 0)
            line.erase(0, 3);
        auto entry = trim(std::string_view(line).substr(0, line.find('#')));
        const bool exclude = !entry.empty() && entry.front() == '-';
        if (exclude)
            entry.remove_prefix(1);
        unsigned id = 0;
        if (!parseCarId(entry, id))
            continue;
        if (exclude && id <= INT_MAX)
            excludedCarIds.insert(static_cast<int>(id));
        else if (!exclude)
            includedIds.insert(id);
    }

    // Models reference the archive's media name. Include replacement archives
    // as well as packs that receive a new ID from the platform.
    std::error_code ec;
    const auto packs = gameDir / L"fh2-cars";
    for (fs::directory_iterator pack(packs, ec), end; pack != end; pack.increment(ec)) {
        std::error_code itemError;
        if (!pack->is_directory(itemError))
            continue;
        const auto cars = pack->path() / L"media" / L"cars";
        for (fs::directory_iterator car(cars, itemError); car != end; car.increment(itemError)) {
            std::error_code typeError;
            if (car->is_directory(typeError))
                excludedPackCars.insert(lowerAscii(car->path().filename().u8string()));
            else if (car->is_regular_file(typeError) && lowerAscii(car->path().extension().u8string()) == ".zip")
                excludedPackCars.insert(lowerAscii(car->path().stem().u8string()));
        }
    }

    std::ifstream ids(mods / L"platform-car-ids.txt");
    for (std::string line; std::getline(ids, line);) {
        const auto separator = line.find('\t');
        unsigned id = 0;
        if (separator != std::string::npos && parseCarId(std::string_view(line).substr(separator + 1), id) &&
            includedIds.count(id))
            excludedPackCars.erase(lowerAscii(line.substr(0, separator)));
    }
}

struct ScenePart {
    unsigned char* record;
    std::string path;
    std::uint16_t originalMask;
};
thread_local std::vector<ScenePart>* sceneParts = nullptr;

bool copyAssetPath(const unsigned char* path, char* output, std::size_t capacity) {
    if (!path)
        return false;
    __try {
        const auto length = *reinterpret_cast<const std::size_t*>(path + 0x10);
        const auto allocation = *reinterpret_cast<const std::size_t*>(path + 0x18);
        if (!length || length >= capacity || length > allocation || allocation < 15)
            return false;
        const char* text = allocation < 16 ? reinterpret_cast<const char*>(path)
                                           : *reinterpret_cast<const char* const*>(path);
        for (std::size_t index = 0; index < length; ++index) {
            const auto value = static_cast<unsigned char>(text[index]);
            if (value < 0x20 || value > 0x7E)
                return false;
            char lower = value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
            output[index] = lower == '/' ? '\\' : lower;
        }
        output[length] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readCarMediaName(int id, char* output, std::size_t capacity) {
    __try {
        // FH2 builds this tree from SELECT MediaName, Id FROM Data_Car
        // after opening the active database and applying its modifications.
        const auto* head = *carMediaNames;
        if (!head)
            return false;
        const auto* node = *reinterpret_cast<const unsigned char* const*>(head + 8);
        for (unsigned depth = 0; node && node != head && depth < 64; ++depth) {
            if (node[0x19])
                break;
            const auto key = *reinterpret_cast<const int*>(node + 0x20);
            if (key == id)
                return copyAssetPath(node + 0x28, output, capacity);
            node = *reinterpret_cast<const unsigned char* const*>(node + (id < key ? 0 : 0x10));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

bool permitsMediaLod(const std::string& mediaName) {
    if (excludedPackCars.count(mediaName))
        return false;
    if (carMediaNames) {
        for (const int id : excludedCarIds) {
            char excluded[128];
            if (readCarMediaName(id, excluded, sizeof excluded) && mediaName == excluded)
                return false;
        }
    }
    return true;
}

void logMask(const char* label, const char* path, std::uint16_t mask) {
    char message[640];
    std::snprintf(message, sizeof message, "%s 0x%04X: %s",
                  label, static_cast<unsigned>(mask), path);
    platform->log(mod, message);
}

void logAppliedCar(std::string_view path) {
    const auto separator = path.find('\\', kCarsRoot.size());
    if (separator == std::string_view::npos || separator == kCarsRoot.size())
        return;
    const std::string car(path.substr(kCarsRoot.size(), separator - kCarsRoot.size()));
    {
        std::lock_guard<std::mutex> lock(summaryMutex);
        if (!loggedCars.insert(car).second)
            return;
    }
    const std::string message = "Applied showroom LOD to " + car;
    platform->log(mod, message.c_str());
}

void changeDebugLog(void*, const char*, int value) {
    debugLog.store(value != 0);
    if (!WritePrivateProfileStringW(L"Logging", L"DebugLog", value ? L"1" : L"0", settingsPath.c_str()))
        platform->log(mod, "Could not save the Debug log setting.");
}

void changeAutoshowPreview(void*, const char*, int value) {
    if (!WritePrivateProfileStringW(L"Autoshow", L"Preview", value ? L"1" : L"0", settingsPath.c_str()))
        platform->log(mod, "Could not save the Autoshow preview setting.");
}

bool isCarModel(std::string_view path) {
    return path.rfind(kCarsRoot, 0) == 0 && path.size() > kCarsRoot.size() &&
           path.size() >= 9 && path.substr(path.size() - 9) == ".modelbin";
}

bool permitsCarModelLod(std::string_view path) {
    if (!isCarModel(path))
        return false;
    path.remove_prefix(kCarsRoot.size());
    return permitsMediaLod(std::string(path.substr(0, path.find('\\'))));
}

bool endsWith(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

bool isViperPart(std::string_view path, std::string_view part) {
    return path.rfind(kViperScene, 0) == 0 && path.substr(kViperScene.size()) == part;
}

bool supportsMeshSuppression(std::string_view path) {
    const auto name = path.substr(path.find_last_of('\\') + 1);
    return name == "engine_a.modelbin" || name.rfind("enginebay_", 0) == 0 || name.rfind("trunkbay_", 0) == 0 ||
           name.rfind("trunkliner_", 0) == 0 || name.rfind("hoodliner_", 0) == 0 ||
           name == "enginebay.modelbin" || name.rfind("trunkbayf_", 0) == 0 ||
           name.rfind("storage", 0) == 0 ||
           isViperPart(path, "exterior\\hood\\hood_a.modelbin");
}

bool sameAttachment(const ScenePart& a, const ScenePart& b) {
    // Both model records carry the attachment matrix and the resolved bone ID.
    return std::memcmp(a.record + 0x1E0, b.record + 0x1E0, 64) == 0 &&
           std::memcmp(a.record + 0x220, b.record + 0x220, sizeof(std::uint16_t)) == 0;
}

bool isReading(void* reader) {
    using IsReading = bool (*)(void*);
    const auto* vtable = *static_cast<void***>(reader);
    return reinterpret_cast<IsReading>(vtable[0xB8 / sizeof(void*)])(reader);
}

std::uintptr_t readScene(void* scene, void* reader, void* context) {
    if (!isReading(reader))
        return originalReadScene(scene, reader, context);
    std::vector<ScenePart> parts;
    auto* previous = sceneParts;
    sceneParts = &parts;
    const auto result = originalReadScene(scene, reader, context);
    sceneParts = previous;

    for (const auto& showroom : parts) {
        if (showroom.originalMask != kShowroom)
            continue;
        // The Viper's showroom trunk liner is just the hatch struts.
        if (isViperPart(showroom.path, "exterior\\trunk\\trunkliner_a__slod.modelbin") ||
            std::find(std::begin(kAdditiveShowroomParts), std::end(kAdditiveShowroomParts), showroom.path) != std::end(kAdditiveShowroomParts))
            continue;
        if (isViperPart(showroom.path, "exterior\\hood\\hoodhoneycomb_a__slod.modelbin")) {
            std::lock_guard<std::mutex> lock(pairedPartMutex);
            pairedPartAssets.insert(std::string(kViperScene) + "exterior\\hood\\hood_a.modelbin");
            continue;
        }
        constexpr std::string_view enginePath = "exterior\\engine\\engine_a.modelbin";
        constexpr std::string_view rsxScene = "game:\\media\\cars\\acu_rsxtypes_02\\scene\\";
        const bool engineContainsBay = isViperPart(showroom.path, enginePath) ||
            (showroom.path.rfind(rsxScene, 0) == 0 && showroom.path.substr(rsxScene.size()) == enginePath);
        const auto reviewed = std::find_if(std::begin(kReviewedPairs), std::end(kReviewedPairs),
            [&](const auto& pair) { return pair.showroom == showroom.path; });
        if (reviewed == std::end(kReviewedPairs) && !engineContainsBay && !endsWith(showroom.path, kShowroomSuffix))
            continue;
        // These showroom engines include the bay under a different filename.
        std::string stockPath = engineContainsBay
            ? showroom.path.substr(0, showroom.path.find_last_of('\\') + 1) + "enginebay_a.modelbin"
            : showroom.path.substr(0, showroom.path.size() - kShowroomSuffix.size()) + ".modelbin";
        if (reviewed != std::end(kReviewedPairs))
            stockPath = reviewed->stock;
        const ScenePart* replacement = nullptr;
        for (const auto& stock : parts) {
            if (stock.path != stockPath || !(stock.originalMask & kLod0) || !sameAttachment(showroom, stock))
                continue;
            if (replacement) {
                replacement = nullptr;
                break;
            }
            replacement = &stock;
        }
        if (replacement) {
            const std::string_view stockName = std::string_view(replacement->path).substr(
                replacement->path.find_last_of('\\') + 1);
            // A hood or liner already present in the native showroom layer
            // can share that layer with a separate strut or hinge model.
            if ((replacement->originalMask & kShowroom) &&
                (stockName.rfind("hood_", 0) == 0 || stockName.rfind("hoodliner_", 0) == 0))
                continue;

            auto& mask = *reinterpret_cast<std::uint16_t*>(replacement->record + 0x1D2);
            // The Enzo stock engine also contains bay lining shared with LODS.
            if (replacement->path != kEnzoEngine)
                mask &= ~kLod0;
            if (supportsMeshSuppression(replacement->path)) {
                std::lock_guard<std::mutex> lock(pairedPartMutex);
                pairedPartAssets.insert(replacement->path);
            }
            if (replacement->path != kEnzoEngine && debugLog.load() &&
                sceneMessages.fetch_add(1, std::memory_order_relaxed) < 240)
                logMask("Cleared paired stock LOD0; mask is", replacement->path.c_str(), mask);
        }
    }
    return result;
}

bool hasPairedReplacement(const char* path) {
    if (!supportsMeshSuppression(path))
        return false;
    std::lock_guard<std::mutex> lock(pairedPartMutex);
    return pairedPartAssets.count(path) != 0;
}

void suppressPairedLod0(unsigned char* model, const char* path) {
    auto& mask = *reinterpret_cast<std::uint16_t*>(model + 6);
    if (!(mask & kLod0) || !hasPairedReplacement(path))
        return;
    auto* mesh = *reinterpret_cast<unsigned char**>(model + 0x98);
    const auto count = *reinterpret_cast<const std::size_t*>(model + 0xA0);
    if (!mesh || !count || count > 4096)
        return;

    const bool honeycombOnly = isViperPart(path, "exterior\\hood\\hood_a.modelbin");
    const bool retainEnzoBay = path == kEnzoEngine;
    bool suppressed = false;
    for (std::size_t index = 0; index < count; ++index, mesh += 0x1A0) {
        auto& meshMask = *reinterpret_cast<std::uint16_t*>(mesh + 0x124);
        if (!(meshMask & kLod0))
            continue;
        if (retainEnzoBay && (meshMask & kShowroom))
            continue;
        if (honeycombOnly) {
            char name[256];
            if (!copyAssetPath(mesh + 0x100, name, sizeof name) ||
                std::strcmp(name, "hoodhoneycomb_a_lod0") != 0)
                continue;
        }
        meshMask &= ~kLod0;
        suppressed = true;
    }
    if (!honeycombOnly && !retainEnzoBay)
        mask &= ~kLod0;
    if (suppressed && debugLog.load())
        logMask("Suppressed LOD0 meshes in paired model; mask is", path, mask);
}

std::uintptr_t readSceneModel(void* record, void* reader, void* context) {
    const auto result = originalReadSceneModel(record, reader, context);
    auto* bytes = static_cast<unsigned char*>(record);
    char path[512];
    if (!isReading(reader) || !copyAssetPath(bytes + 0x18, path, sizeof path) || !permitsCarModelLod(path))
        return result;

    // The native carbin reader stores the rendering LOD mask here before
    // the scene builds the list of models to load.
    auto& mask = *reinterpret_cast<std::uint16_t*>(bytes + 0x1D2);
    if (sceneParts && (mask == kShowroom || (mask & kLod0)))
        sceneParts->push_back({bytes, path, mask});
    if (mask == kShowroom) {
        // The RS 6 engine is authored for the shadow pass only.
        if (std::string_view(path) == "game:\\media\\cars\\aud_rs6_15\\scene\\exterior\\engine\\engine_a.modelbin") {
            auto& drawGroups = *reinterpret_cast<std::uint32_t*>(bytes + 0x1D4);
            if (drawGroups == 4) {
                drawGroups |= 1;
                if (debugLog.load())
                    logMask("Enabled exterior draw group for", path, static_cast<std::uint16_t>(drawGroups));
            }
        }
        mask |= kLod0;
        if (debugLog.load() && sceneMessages.fetch_add(1, std::memory_order_relaxed) < 240)
            logMask("Promoted car-scene LOD mask to", path, mask);
    }
    return result;
}

bool isReviewedFlatMesh(const unsigned char* mesh, std::string_view path, std::uint16_t mask) {
    const auto material = *reinterpret_cast<const std::uint16_t*>(mesh + 0x120);
    for (const auto& rule : kReviewedFlatMeshes) {
        if (rule.path != path || rule.material != material || !(rule.mask & mask))
            continue;
        char name[256];
        if (!copyAssetPath(mesh + 0x100, name, sizeof name))
            continue;
        std::string_view meshName(name);
        while (!meshName.empty() && meshName.back() == ' ')
            meshName.remove_suffix(1);
        if (rule.name == meshName)
            return true;
    }
    return false;
}

void promoteParsedModel(unsigned char* model, const char* path) {
    auto& mask = *reinterpret_cast<std::uint16_t*>(model + 6);
    const bool hasShowroom = (mask & kShowroom) != 0;
    if (!hasShowroom && std::none_of(std::begin(kReviewedFlatMeshes), std::end(kReviewedFlatMeshes),
        [&](const auto& rule) { return rule.path == path; }))
        return;
    auto* mesh = *reinterpret_cast<unsigned char**>(model + 0x98);
    const auto count = *reinterpret_cast<const std::size_t*>(model + 0xA0);
    if (!mesh || !count || count > 4096)
        return;

    std::vector<std::string> lod0Names;
    if (hasShowroom && (mask & kLod0)) {
        for (std::size_t index = 0; index < count; ++index) {
            const auto* candidate = mesh + index * 0x1A0;
            if (!(*reinterpret_cast<const std::uint16_t*>(candidate + 0x124) & kLod0))
                continue;
            char name[256];
            if (copyAssetPath(candidate + 0x100, name, sizeof name)) {
                std::string_view key(name);
                if (endsWith(key, "_lods0"))
                    key.remove_suffix(6);
                else if (endsWith(key, "_lod0"))
                    key.remove_suffix(5);
                lod0Names.emplace_back(key);
            }
        }
    }

    unsigned promoted = 0;
    for (std::size_t index = 0; index < count; ++index, mesh += 0x1A0) {
        const auto material = *reinterpret_cast<const std::uint16_t*>(mesh + 0x120);
        auto& meshMask = *reinterpret_cast<std::uint16_t*>(mesh + 0x124);
        if (isReviewedFlatMesh(mesh, path, meshMask)) {
            // Keep native showroom use of this mesh, but exclude it from gameplay LOD0.
            meshMask &= ~kLod0;
            if (debugLog.load())
                logMask("Excluded flat mesh from LOD0 in", path, meshMask);
            continue;
        }
        if (material == 0xFFFF || meshMask != kShowroom || mesh[0x126] != 0xFF || mesh[0x127] != 0xFF)
            continue;
        if (mask & kLod0) {
            char name[256];
            if (!copyAssetPath(mesh + 0x100, name, sizeof name))
                continue;
            std::string_view key(name);
            if (endsWith(key, "_lods"))
                key.remove_suffix(5);
            bool duplicatesLod0 = false;
            for (const auto& existing : lod0Names)
                duplicatesLod0 |= key == existing;
            if (duplicatesLod0)
                continue;
        }
        meshMask |= kLod0;
        mesh[0x126] = 0;
        ++promoted;
    }
    if (promoted) {
        if (model[1] == 0xFF)
            model[1] = 0;
        mask |= kLod0;
        if (!debugLog.load())
            logAppliedCar(path);
        else if (modelMessages.fetch_add(1, std::memory_order_relaxed) < 240)
            logMask("Promoted parsed model LOD mask to", path, mask);
    }
}

bool observeModel(void* model, void* bundle, const void* member) {
    const bool loaded = originalParseModel(model, bundle, member);
    if (!loaded)
        return false;

    char path[512];
    // All three parser call sites pass resource+0xF0; the path is at +0xB8.
    if (!member || !copyAssetPath(reinterpret_cast<const unsigned char*>(
            reinterpret_cast<std::uintptr_t>(member) - 0x38), path, sizeof path))
        return true;
    if (permitsCarModelLod(path)) {
        auto* bytes = static_cast<unsigned char*>(model);
        promoteParsedModel(bytes, path);
        suppressPairedLod0(bytes, path);
    }
    if (!debugLog.load())
        return true;
    const auto mask = *reinterpret_cast<const std::uint16_t*>(
        static_cast<const unsigned char*>(model) + 6);
    const bool car = std::strstr(path, "\\cars\\") != nullptr;
    const bool audiEngine = std::strstr(path, "aud_rs4avant_13\\scene\\exterior\\engine\\") != nullptr;
    const bool explicitShowroom = std::strstr(path, "__slod.modelbin") != nullptr;
    if (!car || (!audiEngine && mask != kShowroom && !explicitShowroom))
        return true;
    if (!audiEngine && modelMessages.fetch_add(1, std::memory_order_relaxed) >= 96)
        return true;

    logMask("Car model loaded with LOD mask", path, mask);
    return true;
}

void observeRenderMode(void* renderer) {
    if (!debugLog.load()) {
        originalApplyRenderMode(renderer);
        return;
    }
    // Both the stateflow setter and direct callers reach this function.
    const auto* bytes = static_cast<const unsigned char*>(renderer);
    const int mode = *reinterpret_cast<const int*>(bytes + 0x3CC);
    const int variant = *reinterpret_cast<const int*>(bytes + 0x3D0);
    char message[128];
    std::snprintf(message, sizeof message, "Applying dynamic render mode: %d (variant %d)",
                  mode, variant);
    platform->log(mod, message);
    originalApplyRenderMode(renderer);
}

std::uintptr_t observeControl(void* control, void* reader) {
    const auto result = originalReadControl(control, reader);
    if (debugLog.load() && *static_cast<const void* const*>(control) == autovistaControlVtable &&
        controlMessages.fetch_add(1, std::memory_order_relaxed) < 32) {
        const auto value = static_cast<const unsigned char*>(control)[8];
        char message[80];
        std::snprintf(message, sizeof message, "Parsed CarDrawAutovista=%u",
                      static_cast<unsigned>(value));
        platform->log(mod, message);
    }
    return result;
}

DWORD WINAPI install(void*) {
    if (platform->azimuth_dir && *platform->azimuth_dir) {
        if (!platform->wait_for_mods(60000)) {
            platform->log(mod, "The platform did not finish loading car packs. LOD hooks were skipped.");
            return 0;
        }
        loadPackPolicy(platform->azimuth_dir);
    }
    auto* game = static_cast<unsigned char*>(platform->wait_for_code(60000));
    if (!game || std::memcmp(game + kParseModelRva, kParseModelCode, sizeof kParseModelCode)
              || std::memcmp(game + kApplyRenderModeRva, kApplyRenderModeCode, sizeof kApplyRenderModeCode)
              || std::memcmp(game + kReadAutovistaRva, kReadAutovistaCode, sizeof kReadAutovistaCode)
              || std::memcmp(game + kReadSceneModelRva, kReadSceneModelCode, sizeof kReadSceneModelCode)
              || std::memcmp(game + kReadSceneRva, kReadSceneCode, sizeof kReadSceneCode)) {
        platform->log(mod, "LOD probe unavailable on this game build.");
        return 0;
    }
    autovistaControlVtable = game + kAutovistaControlVtableRva;
    if (!excludedCarIds.empty()) {
        if (std::memcmp(game + kCarMediaLookupReferenceRva, kCarMediaLookupCode, sizeof kCarMediaLookupCode) != 0) {
            platform->log(mod, "Could not verify the native car ID lookup. LOD hooks were skipped.");
            return 0;
        }
        carMediaNames = reinterpret_cast<const unsigned char* const*>(game + kCarMediaNamesRva);
    }
    if (!platform->hook_function(mod, "Observe model LOD header", game + kParseModelRva,
                                 reinterpret_cast<void*>(observeModel), reinterpret_cast<void**>(&originalParseModel)) ||
        !platform->hook_function(mod, "Observe applied dynamic render mode", game + kApplyRenderModeRva,
                                 reinterpret_cast<void*>(observeRenderMode), reinterpret_cast<void**>(&originalApplyRenderMode)) ||
        !platform->hook_function(mod, "Observe CarDrawAutovista control parser", game + kReadAutovistaRva,
                                 reinterpret_cast<void*>(observeControl), reinterpret_cast<void**>(&originalReadControl)) ||
        !platform->hook_function(mod, "Promote car-scene LOD masks", game + kReadSceneModelRva,
                                 reinterpret_cast<void*>(readSceneModel), reinterpret_cast<void**>(&originalReadSceneModel)) ||
        !platform->hook_function(mod, "Pair showroom models with stock car-scene models", game + kReadSceneRva,
                                 reinterpret_cast<void*>(readScene), reinterpret_cast<void**>(&originalReadScene)) ||
        !platform->enable_hooks(mod, nullptr)) {
        platform->disable_hooks(mod, nullptr);
        platform->log(mod, "Could not enable LOD probe.");
        return 0;
    }
    platform->log(mod, "Runtime showroom LOD promotion active.");
    installCarPreviews(platform, mod, game, autoshowPreview);
    return 0;
}
}

bool permitsPreviewLod(std::wstring_view resourceName) {
    // The preview resource can be a media name or a path to the archive/carbin.
    while (!resourceName.empty()) {
        const auto separator = resourceName.find_first_of(L"\\/");
        const auto part = resourceName.substr(0, separator);
        const auto stem = part.substr(0, part.find(L'.'));
        if (std::all_of(stem.begin(), stem.end(), [](wchar_t c) { return c <= 0x7F; })) {
            std::string mediaName;
            mediaName.reserve(stem.size());
            for (wchar_t c : stem)
                mediaName.push_back(static_cast<char>(c));
            if (!permitsMediaLod(lowerAscii(std::move(mediaName))))
                return false;
        }
        if (separator == std::wstring_view::npos)
            break;
        resourceName.remove_prefix(separator + 1);
    }
    return true;
}

FH2MOD_EXPORT int fh2mod_init(const FH2ModApi* api) {
    if (!api || api->api_version < 3)
        return 1;
    FH2ModInfo info{};
    info.size = sizeof info;
    info.name = "FH2_AutovistaLayer";
    info.version = "0.5.1";
    info.github_repo = "suderek22/FH2_AutovistaLayer";
    info.check_updates = 1;
    info.description = "Includes showroom geometry when the game renders a car at LOD0.";
    mod = api->register_mod(&info);
    if (!mod)
        return 1;
    platform = api;
    if (api->azimuth_dir && *api->azimuth_dir) {
        settingsPath = std::wstring(api->azimuth_dir) + L"\\fh2-mods\\FH2_AutovistaLayer.ini";
        autoshowPreview = GetPrivateProfileIntW(L"Autoshow", L"Preview", 1, settingsPath.c_str()) != 0;
        debugLog.store(GetPrivateProfileIntW(L"Logging", L"DebugLog", 0, settingsPath.c_str()) != 0);
    }
    installPreviewPrompts(api, mod, autoshowPreview);
    if (api->api_version >= 5 && api->add_setting && !settingsPath.empty()) {
        FH2Setting setting{};
        setting.size = sizeof setting;
        setting.key = "DebugLog";
        setting.label = "Debug log";
        setting.description = "Log individual parts and render modes. Off logs one line per car per session.";
        setting.value = debugLog.load() ? 1 : 0;
        setting.on_change = changeDebugLog;
        if (!api->add_setting(mod, &setting))
            platform->log(mod, "Could not register the Debug log setting.");

        FH2Setting previewSetting{};
        previewSetting.size = sizeof previewSetting;
        previewSetting.key = "AutoshowPreview";
        previewSetting.label = "Autoshow preview";
        previewSetting.description = "Enable showroom detail and the Y Explode toggle in the final Autoshow purchase preview.";
        previewSetting.value = autoshowPreview ? 1 : 0;
        previewSetting.needs_restart = 1;
        previewSetting.on_change = changeAutoshowPreview;
        if (!api->add_setting(mod, &previewSetting))
            platform->log(mod, "Could not register the Autoshow preview setting.");
    }
    HANDLE worker = CreateThread(nullptr, 0, install, nullptr, 0, nullptr);
    if (!worker)
        return 1;
    CloseHandle(worker);
    return 0;
}
