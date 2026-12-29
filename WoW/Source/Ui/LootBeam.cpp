#include "LootBeam.h"

#include <cmath>
#include <cstdint>

#include "Engine/Source/ConsoleBase/ConsoleVar.h"
#include "Engine/Source/ConsoleBase/Types.h"
#include "Engine/Source/Gx/CGxDevice/CGxDevice.h"
#include "Engine/Source/Gx/CGxVertexPC.h"
#include "Engine/Source/Gx/Gx.h"
#include "Engine/Source/Gx/Types.h"
#include "Engine/Source/Tempest/C3Vector.h"
#include "Engine/Source/Tempest/C44Matrix.h"
#include "Engine/Source/Tempest/CFrustum.h"
#include "Engine/Source/Tempest/CImVector.h"
#include "Engine/Source/Tempest/CRect.h"
#include "WoW/Source/DB/Rec/LockRec.h"
#include "WoW/Source/Object/GameObject.h"
#include "WoW/Source/Object/GameObjectDef.h"
#include "WoW/Source/Object/ObjectClient/GameObject_C.h"
#include "WoW/Source/Object/ObjectClient/Object_C.h"
#include "WoW/Source/Object/ObjectClient/Unit_C.h"
#include "WoW/Source/Object/Unit.h"
#include "WoW/Source/ObjectMgrClient/ObjectMgrClient.h"
#include "WoW/Source/Ui/LootFrame.h"
#include "WoW/Source/WorldClient/FrameTime.h"
#include "WoW/Source/WorldClient/World.h"

// The beam categories a corpse's or chest's loot can fall into. kTierCurrency is money-only loot;
// the rest are item qualities in order (quality q maps to q + kTierPoor).
enum GearTier {
    kTierCurrency = 0, // money-only loot
    kTierPoor,         // quality 0  grey
    kTierCommon,       // quality 1  white
    kTierUncommon,     // quality 2  green
    kTierRare,         // quality 3  blue
    kTierEpic,         // quality 4  purple
    kTierLegendary,    // quality 5  orange
    kTierArtifact,     // quality 6  gold
    kTierHeirloom,     // quality 7  cyan
    kTierCount
};

namespace {

const float kTwoPi = 6.2831853f;

// Optional server-side hint written into UNIT_FIELD_PADDING: 1..8 = quality 0..7 + 1, 9 = coins only.
const uint32_t kLootBeamQualityMax = 7;
const uint32_t kLootBeamCurrencyHint = 9;

const float kMaxDistanceUnlimited = 200.0f;
const float kPulseDepth = 0.20f;
const float kPulseSpeed = 1.60f;
const float kFadeInSec = 0.35f;
const float kFadeOutSec = 0.70f;

const int kMaxBeacons = 512; // corpses/objects beamed at once; farthest slot yields when full
const int kMaxSparkles = 32; // mote field size a single beacon can carry

const int kBeamMaxRows = 64;
const int kBeamMaxCols = 4;

// Per-beacon worst case and per-batch buffers (staying inside 16-bit index limit; flushed as
// multiple DrawCalls when a frame exceeds one batch).
const int kMaxBeaconVertices = (kBeamMaxRows + 1) * (kBeamMaxCols + 1) + kMaxSparkles * 17;
const int kMaxBeaconIndices = kBeamMaxRows * kBeamMaxCols * 6 + kMaxSparkles * 8 * 9;
const int kBatchMaxVertices = 32768;
const int kBatchMaxIndices = 131072;

struct Sparkle {
    C3Vector pos;         // offset from the beacon base, yards
    C3Vector vel;         // drift velocity, yards/s
    float age;            // seconds lived
    float life;           // seconds before respawn
    float twinkle;        // flicker phase, radians
    float twinkleSpeed;   // radians/s
};

enum BeaconKind : uint8_t {
    kBeaconCorpse = 0,
    kBeaconHerb,
    kBeaconOre,
    kBeaconChest,
};

struct Beacon {
    uint64_t guid;
    C3Vector pos;
    float fade;   // 0..1 opacity multiplier
    int tier;     // rarest GearTier known, -1 until known
    BeaconKind kind;
    bool seen;    // qualified this frame
    Sparkle sparkles[kMaxSparkles];
    uint32_t rngSeed;
};

struct BeamStyle {
    bool enabled;
    bool gatherEnabled;
    float height;
    float baseOffset;
    float beamWidth;
    float gatherHeight;
    float gatherBaseOffset;
    float gatherWidth;
    float widthPerYard;
    float color[3]; // fallback tint while loot tier is unknown
    float beamAlpha;
    float maxDistance;
    bool throughWalls;
    bool lootColor;
    int sparkleCount;
    float sparkleSize;
    float sparkleAlpha;
    float sparkleRise;
    float sparkleDrift;
    float sparkleLife;
    float sparkleTwinkle;
    int minTier;
};

CVar* s_cvEnabled = nullptr;
CVar* s_cvGatherEnabled = nullptr;
CVar* s_cvLootColor = nullptr;
CVar* s_cvThroughWalls = nullptr;
CVar* s_cvHeight = nullptr;
CVar* s_cvWidth = nullptr;
CVar* s_cvGatherHeight = nullptr;
CVar* s_cvGatherWidth = nullptr;
CVar* s_cvAlpha = nullptr;
CVar* s_cvMaxDistance = nullptr;
CVar* s_cvMinQuality = nullptr;
CVar* s_cvSparkleCount = nullptr;

Beacon s_beacons[kMaxBeacons];
int s_trackedCount = 0;
int s_visibleCount = 0;

uint64_t s_lootGuid = 0;
int s_lootTier = -1;

uint32_t s_lastMapId = 0xFFFFFFFF;
float s_phase = 0.0f;

CGxVertexPC s_vertices[kBatchMaxVertices];
uint16_t s_indices[kBatchMaxIndices];
int s_vertexCount = 0;
int s_indexCount = 0;

float Clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

uint32_t NextRandom(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

float Random01(uint32_t& state) {
    return static_cast<float>(NextRandom(state) >> 8) * (1.0f / 16777216.0f);
}

float CvarFloat(CVar* var, float fallback) {
    return var ? var->m_floatValue : fallback;
}

int CvarInt(CVar* var, int fallback) {
    return var ? var->m_intValue : fallback;
}

void ReadStyle(BeamStyle& style) {
    style.enabled = CvarInt(s_cvEnabled, 0) != 0;
    style.gatherEnabled = CvarInt(s_cvGatherEnabled, 0) != 0;
    style.height = CvarFloat(s_cvHeight, 6.5f);
    style.baseOffset = 0.10f;
    style.beamWidth = CvarFloat(s_cvWidth, 0.65f);
    style.gatherHeight = CvarFloat(s_cvGatherHeight, 54.0f);
    style.gatherBaseOffset = 0.25f;
    style.gatherWidth = CvarFloat(s_cvGatherWidth, 2.0f);
    style.widthPerYard = 0.010f;
    style.color[0] = 1.00f;
    style.color[1] = 0.85f;
    style.color[2] = 0.22f;
    style.beamAlpha = CvarFloat(s_cvAlpha, 0.65f);
    const float rawMaxDistance = CvarFloat(s_cvMaxDistance, kMaxDistanceUnlimited);
    style.maxDistance = (rawMaxDistance <= 0.0f || rawMaxDistance >= kMaxDistanceUnlimited) ? 0.0f : rawMaxDistance;
    style.throughWalls = CvarInt(s_cvThroughWalls, 0) != 0;
    style.lootColor = CvarInt(s_cvLootColor, 1) != 0;
    style.sparkleCount = CvarInt(s_cvSparkleCount, 32);
    style.sparkleSize = 0.042f;
    style.sparkleAlpha = 1.00f;
    style.sparkleRise = 1.00f;
    style.sparkleDrift = 0.05f;
    style.sparkleLife = 2.40f;
    style.sparkleTwinkle = 6.00f;
    style.minTier = CvarInt(s_cvMinQuality, 0);

    if (style.height < 0.5f) {
        style.height = 0.5f;
    }

    if (style.beamWidth < 0.05f) {
        style.beamWidth = 0.05f;
    }

    if (style.gatherHeight < 0.5f) {
        style.gatherHeight = 0.5f;
    }

    if (style.gatherWidth < 0.05f) {
        style.gatherWidth = 0.05f;
    }

    if (style.sparkleCount < 0) {
        style.sparkleCount = 0;
    }

    if (style.sparkleCount > kMaxSparkles) {
        style.sparkleCount = kMaxSparkles;
    }

    if (style.minTier < 0) {
        style.minTier = 0;
    }

    if (style.minTier >= kTierCount) {
        style.minTier = kTierCount - 1;
    }
}

void TierColor(int tier, float rgb[3]) {
    static const float s_palette[kTierCount][3] = {
        { 1.00f, 0.85f, 0.22f }, // kTierCurrency  warm gold (distinct from flame orange)
        { 0.42f, 0.42f, 0.45f }, // kTierPoor      dim cool grey
        { 0.95f, 0.95f, 0.95f }, // kTierCommon    clean white
        { 0.08f, 1.00f, 0.08f }, // kTierUncommon  vivid green
        { 0.05f, 0.45f, 1.00f }, // kTierRare      vivid sapphire blue
        { 0.72f, 0.05f, 1.00f }, // kTierEpic      vivid rich purple
        { 1.00f, 0.36f, 0.00f }, // kTierLegendary vivid flame orange
        { 0.92f, 0.80f, 0.50f }, // kTierArtifact  artifact champagne gold
        { 0.00f, 0.88f, 1.00f }, // kTierHeirloom  bright cyan
    };

    if (tier < 0 || tier >= kTierCount) {
        return;
    }

    rgb[0] = s_palette[tier][0];
    rgb[1] = s_palette[tier][1];
    rgb[2] = s_palette[tier][2];
}

void BeamMetricsForKind(BeaconKind kind, const BeamStyle& style, float& baseOffset, float& height, float& width) {
    if (kind == kBeaconCorpse) {
        baseOffset = style.baseOffset;
        height = style.height;
        width = style.beamWidth;
    } else {
        baseOffset = style.gatherBaseOffset;
        height = style.gatherHeight;
        width = style.gatherWidth;
    }
}

void GatherColor(BeaconKind kind, float rgb[3]) {
    switch (kind) {
        case kBeaconHerb:
            rgb[0] = 0.08f;
            rgb[1] = 1.00f;
            rgb[2] = 0.30f; // 亮翠绿
            break;
        case kBeaconOre:
            rgb[0] = 1.00f;
            rgb[1] = 0.28f;
            rgb[2] = 0.78f; // 浅紫红色
            break;
        default:
            rgb[0] = 1.00f;
            rgb[1] = 0.10f;
            rgb[2] = 0.12f; // 鲜红色
            break;
    }
}

// --- sparkle simulation ---------------------------------------------------------------------

void SpawnSparkle(Sparkle& sp, uint32_t& rng, const BeamStyle& style, float baseOffset, float height, float beamWidth) {
    const float top = height > baseOffset + 0.1f ? height : baseOffset + 0.1f;
    const float span = top - baseOffset;
    const float riseScale = span < 6.5f ? (span / 6.5f) : sqrtf(span / 6.5f);
    const float driftScale = beamWidth > 0.65f ? (beamWidth / 0.65f) : 1.0f;
    const float ang = Random01(rng) * kTwoPi;
    const float rad = sqrtf(Random01(rng)) * beamWidth * 1.5f;
    const float dir = Random01(rng) * kTwoPi;
    const float drift = style.sparkleDrift * driftScale * (0.4f + 1.2f * Random01(rng));

    sp.vel.x = cosf(dir) * drift;
    sp.vel.y = sinf(dir) * drift;
    sp.vel.z = style.sparkleRise * riseScale * (0.5f + Random01(rng));
    sp.life = style.sparkleLife * (0.6f + 0.8f * Random01(rng));
    sp.age = Random01(rng) * sp.life * 0.5f;
    sp.twinkle = Random01(rng) * kTwoPi;
    sp.twinkleSpeed = style.sparkleTwinkle * (0.6f + 0.8f * Random01(rng));

    const float h = fminf(fminf(Random01(rng), Random01(rng)), Random01(rng));
    sp.pos.x = cosf(ang) * rad + sp.vel.x * sp.age;
    sp.pos.y = sinf(ang) * rad + sp.vel.y * sp.age;
    sp.pos.z = baseOffset + span * 0.85f * h + sp.vel.z * sp.age;
}

void AdvanceSparkle(Sparkle& sp, uint32_t& rng, const BeamStyle& style, float baseOffset, float height, float beamWidth, float top, float dt) {
    sp.age += dt;
    sp.pos.x += sp.vel.x * dt;
    sp.pos.y += sp.vel.y * dt;
    sp.pos.z += sp.vel.z * dt;
    sp.twinkle += sp.twinkleSpeed * dt;

    if (sp.age >= sp.life || sp.pos.z > top) {
        SpawnSparkle(sp, rng, style, baseOffset, height, beamWidth);
    }
}

void SeedSparkles(Beacon& b, const BeamStyle& style) {
    uint32_t seed = static_cast<uint32_t>(b.guid) ^ static_cast<uint32_t>(b.guid >> 32);
    seed ^= 0x9E3779B9u;

    if (!seed) {
        seed = 0xA341316Cu;
    }

    b.rngSeed = seed;

    float baseOffset = 0.0f;
    float height = 0.0f;
    float beamWidth = 0.0f;
    BeamMetricsForKind(b.kind, style, baseOffset, height, beamWidth);

    for (int i = 0; i < kMaxSparkles; i++) {
        SpawnSparkle(b.sparkles[i], b.rngSeed, style, baseOffset, height, beamWidth);
    }
}

// --- tier resolution ------------------------------------------------------------------------

int ReadLootTier() {
    if (!CGLootInfo::m_lootObj) {
        return -1;
    }

    const int count = CGLootWindow::GetNumLootItems();
    const int first = CGLootInfo::m_coins ? 1 : 0; // slot 0 is the coin entry
    int best = -1;

    for (int slot = first; slot < count; slot++) {
        const int quality = CGLootWindow::GetLootItemRarity(static_cast<uint32_t>(slot));

        if (quality >= 0 && quality > best) {
            best = quality;
        }
    }

    if (best >= 0) {
        return best + kTierPoor;
    }

    // Only pure coins return currency tier; retry if item slots exist but are not cached yet.
    if (CGLootInfo::m_coins && count <= first) {
        return kTierCurrency;
    }

    return -1;
}

bool UnitLootBeamTier(const CGUnitData* data, int& tier) {
    const uint32_t value = data->m_unitFieldPadding;

    if (value == kLootBeamCurrencyHint) {
        tier = kTierCurrency;
        return true;
    }

    if (value < 1 || value > kLootBeamQualityMax + 1) {
        return false;
    }

    tier = static_cast<int>(value);
    return true;
}

// --- frame scan -----------------------------------------------------------------------------

bool ClassifyGatherObject(const CGGameObject_C* go, BeaconKind& kind) {
    if (!go || !go->m_gameObject || go->m_gameObject->m_typeID != TYPE_CHEST || !go->CanUse()) {
        return false;
    }

    LockRec* lock = go->GetLockRec();

    if (lock) {
        for (uint32_t i = 0; i < 8; i++) {
            if (lock->m_type[i] == 2) {
                if (lock->m_index[i] == 2) {
                    kind = kBeaconHerb;
                    return true;
                }

                if (lock->m_index[i] == 3) {
                    kind = kBeaconOre;
                    return true;
                }
            }
        }
    }

    kind = kBeaconChest;
    return true;
}

Beacon* TrackBeacon(uint64_t guid, BeaconKind kind, const C3Vector& position, const BeamStyle& style) {
    const C3Vector& eye = CWorldScene::s_activeWorldView;
    const float dx = position.x - eye.x;
    const float dy = position.y - eye.y;
    const float dz = position.z - eye.z;
    const float distSq = dx * dx + dy * dy + dz * dz;

    if (style.maxDistance > 0.0f && distSq > style.maxDistance * style.maxDistance) {
        return nullptr;
    }

    Beacon* beacon = nullptr;

    for (int i = 0; i < s_trackedCount; i++) {
        if (s_beacons[i].guid == guid) {
            beacon = &s_beacons[i];
            break;
        }
    }

    if (!beacon) {
        if (s_trackedCount < kMaxBeacons) {
            beacon = &s_beacons[s_trackedCount++];
        } else {
            int farthestIdx = 0;
            float farthestDistSq = -1.0f;

            for (int i = 0; i < s_trackedCount; i++) {
                const float ox = s_beacons[i].pos.x - eye.x;
                const float oy = s_beacons[i].pos.y - eye.y;
                const float oz = s_beacons[i].pos.z - eye.z;
                const float dSq = ox * ox + oy * oy + oz * oz;

                if (dSq > farthestDistSq) {
                    farthestDistSq = dSq;
                    farthestIdx = i;
                }
            }

            if (distSq >= farthestDistSq) {
                return nullptr;
            }

            beacon = &s_beacons[farthestIdx];
        }

        beacon->guid = guid;
        beacon->fade = 0.0f;
        beacon->tier = -1;
        beacon->kind = kind;
        SeedSparkles(*beacon, style);
    }

    beacon->kind = kind;
    beacon->pos = position;
    beacon->seen = true;
    return beacon;
}

int32_t LootBeamEnumProc(WOWGUID guid, void* param) {
    const BeamStyle& style = *static_cast<const BeamStyle*>(param);
    CGObject_C* obj = ClntObjMgrObjectPtr(guid, TYPE_OBJECT, __FILE__, __LINE__);

    if (!obj || !obj->m_obj) {
        return 1;
    }

    const uint32_t type = obj->m_obj->m_type;

    if (style.enabled && (type & TYPE_UNIT)) {
        if (type & TYPE_PLAYER) {
            return 1;
        }

        CGUnit_C* unit = static_cast<CGUnit_C*>(obj);
        CGUnitData* data = unit->m_unit;

        if (!data || !unit->m_movement || !unit->CanBeLooted(FrameTime::s_curTimeMs)) {
            return 1;
        }

        Beacon* beacon = TrackBeacon(guid.m_guid, kBeaconCorpse, unit->GetPosition(), style);

        if (!beacon) {
            return 1;
        }

        int serverTier = -1;

        if (style.lootColor && UnitLootBeamTier(data, serverTier) && serverTier > beacon->tier) {
            beacon->tier = serverTier;
        }

        return 1;
    }

    if (style.gatherEnabled && (type & TYPE_GAMEOBJECT)) {
        CGGameObject_C* go = static_cast<CGGameObject_C*>(obj);
        BeaconKind kind = kBeaconChest;

        if (ClassifyGatherObject(go, kind)) {
            TrackBeacon(guid.m_guid, kind, go->GetPosition(), style);
        }
    }

    return 1;
}

void ScanLoot(const BeamStyle& style) {
    if (!style.lootColor) {
        s_lootGuid = 0;
        s_lootTier = -1;
        return;
    }

    const uint64_t guid = CGLootInfo::m_lootObj.m_guid;

    if (guid != s_lootGuid) {
        s_lootGuid = guid;
        s_lootTier = guid ? ReadLootTier() : -1;
    } else if (guid && s_lootTier < 0) {
        s_lootTier = ReadLootTier();
    }

    if (s_lootTier < 0) {
        return;
    }

    for (int i = 0; i < s_trackedCount; i++) {
        if ((s_beacons[i].kind == kBeaconCorpse || s_beacons[i].kind == kBeaconChest) && s_beacons[i].guid == s_lootGuid && s_lootTier > s_beacons[i].tier) {
            s_beacons[i].tier = s_lootTier;
        }
    }
}

void UpdateFade(float dt, const BeamStyle& style) {
    const float inRate = 1.0f / kFadeInSec;
    const float outRate = 1.0f / kFadeOutSec;
    int kept = 0;
    int visible = 0;

    for (int i = 0; i < s_trackedCount; i++) {
        Beacon& beacon = s_beacons[i];

        if (beacon.seen) {
            beacon.fade += inRate * dt;

            if (beacon.fade > 1.0f) {
                beacon.fade = 1.0f;
            }
        } else {
            beacon.fade -= outRate * dt;

            if (beacon.fade <= 0.0f) {
                continue;
            }
        }

        if (beacon.fade > 0.001f) {
            visible++;

            if (style.sparkleCount > 0) {
                float baseOffset = 0.0f;
                float height = 0.0f;
                float beamWidth = 0.0f;
                BeamMetricsForKind(beacon.kind, style, baseOffset, height, beamWidth);
                const float top = height > baseOffset + 0.1f ? height : baseOffset + 0.1f;

                for (int s = 0; s < style.sparkleCount; s++) {
                    AdvanceSparkle(beacon.sparkles[s], beacon.rngSeed, style, baseOffset, height, beamWidth, top, dt);
                }
            }
        }

        if (kept != i) {
            s_beacons[kept] = beacon;
        }

        kept++;
    }

    s_trackedCount = kept;
    s_visibleCount = visible;
}

// --- geometry -------------------------------------------------------------------------------

float SoftEdge(float x) {
    const float a = Clamp01(x);
    return 1.0f - a * a * (3.0f - 2.0f * a);
}

float BeamVertical(float t) {
    const float kRise = 0.22f;

    if (t < kRise) {
        return 1.0f - SoftEdge(t / kRise);
    }

    return SoftEdge((t - kRise) / (1.0f - kRise));
}

CImVector PackColor(float alpha, const float rgb[3]) {
    const uint8_t a = static_cast<uint8_t>(Clamp01(alpha) * 255.0f + 0.5f);
    const uint8_t r = static_cast<uint8_t>(Clamp01(rgb[0]) * 255.0f + 0.5f);
    const uint8_t g = static_cast<uint8_t>(Clamp01(rgb[1]) * 255.0f + 0.5f);
    const uint8_t b = static_cast<uint8_t>(Clamp01(rgb[2]) * 255.0f + 0.5f);
    return CImVector(b, g, r, a);
}

CImVector PackTint(float alpha, const float rgb[3], float whiten) {
    const float c[3] = {
        rgb[0] + (1.0f - rgb[0]) * whiten,
        rgb[1] + (1.0f - rgb[1]) * whiten,
        rgb[2] + (1.0f - rgb[2]) * whiten,
    };
    return PackColor(alpha, c);
}

void WindowSize(float& width, float& height) {
    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    width = window.maxX - window.minX;
    height = window.maxY - window.minY;

    if (width <= 0.0f || height <= 0.0f) {
        width = 1024.0f;
        height = 768.0f;
    }
}

int AddVertex(const C3Vector& position, const CImVector& color) {
    if (s_vertexCount >= kBatchMaxVertices) {
        return -1;
    }

    s_vertices[s_vertexCount].p = position;
    s_vertices[s_vertexCount].c = color;
    return s_vertexCount++;
}

void AddTriangle(int a, int b, int c) {
    if (a < 0 || b < 0 || c < 0 || s_indexCount + 3 > kBatchMaxIndices) {
        return;
    }

    s_indices[s_indexCount++] = static_cast<uint16_t>(a);
    s_indices[s_indexCount++] = static_cast<uint16_t>(b);
    s_indices[s_indexCount++] = static_cast<uint16_t>(c);
}

void QueueBeamColumn(const C3Vector& pos, float baseOffset, float height, float beamWidth,
                     const BeamStyle& style, float projScaleX, float projScaleY,
                     float alphaScale, const float rgb[3]) {
    const C3Vector& eye = CWorldScene::s_activeWorldView;
    const float dx = eye.x - pos.x;
    const float dy = eye.y - pos.y;
    const float dz = eye.z - pos.z;
    const float len = sqrtf(dx * dx + dy * dy);
    const float dist = sqrtf(dx * dx + dy * dy + dz * dz);

    float fx = 1.0f;
    float fy = 0.0f;

    if (len > 1e-3f) {
        fx = dx / len;
        fy = dy / len;
    }

    const float sx = -fy;
    const float sy = fx;

    const float minHalfWidth = style.widthPerYard * dist;
    const float baseZ = pos.z + baseOffset;
    const float topZ = pos.z + (height > baseOffset + 0.1f ? height : baseOffset + 0.1f);

    if (baseZ >= topZ - 0.05f) {
        return;
    }

    const float spanZ = topZ - baseZ;

    int rows = kBeamMaxRows;
    int cols = kBeamMaxCols;

    if (dist > 0.5f) {
        const float invDist = 1.0f / dist;
        const float pxH = projScaleY * spanZ * invDist;
        const float pxW = projScaleX * (2.0f * beamWidth) * invDist;
        rows = static_cast<int>(pxH / 5.0f) + 1;
        cols = static_cast<int>(pxW / 5.0f) + 1;

        if (rows < 4) {
            rows = 4;
        } else if (rows > kBeamMaxRows) {
            rows = kBeamMaxRows;
        }

        if (cols < 2) {
            cols = 2;
        } else if (cols > kBeamMaxCols) {
            cols = kBeamMaxCols;
        }
    }

    if (s_vertexCount + (rows + 1) * (cols + 1) > kBatchMaxVertices || s_indexCount + rows * cols * 6 > kBatchMaxIndices) {
        return;
    }

    const int firstVertex = s_vertexCount;

    for (int r = 0; r <= rows; r++) {
        const float t = static_cast<float>(r) / static_cast<float>(rows);
        const float w = beamWidth * (1.0f - 0.55f * t) > minHalfWidth ? beamWidth * (1.0f - 0.55f * t) : minHalfWidth;
        const float v = BeamVertical(t);
        const float z = baseZ + spanZ * t;

        for (int c = 0; c <= cols; c++) {
            const float u = -1.0f + 2.0f * static_cast<float>(c) / static_cast<float>(cols);
            const float h = SoftEdge(fabsf(u));
            const C3Vector vertex(pos.x + sx * (w * u), pos.y + sy * (w * u), z);
            const CImVector color = PackTint(style.beamAlpha * v * h * alphaScale, rgb, 0.10f * h * (1.0f - 0.3f * t));
            AddVertex(vertex, color);
        }
    }

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            const int v00 = firstVertex + r * (cols + 1) + c;
            const int v10 = v00 + 1;
            const int v01 = v00 + cols + 1;
            const int v11 = v01 + 1;
            AddTriangle(v00, v10, v11);
            AddTriangle(v00, v11, v01);
        }
    }
}

void QueueSparkles(const C3Vector& pos, float height, float beamWidth,
                   const Sparkle* sparkles, int count, const BeamStyle& style,
                   float alphaScale, const float rgb[3]) {
    if (count <= 0) {
        return;
    }

    static const float kCos[8] = { 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f };
    static const float kSin[8] = { 0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f };

    float sizeScale = sqrtf((beamWidth / 0.65f) * 0.5f + (height / 6.5f) * 0.5f);

    if (sizeScale < 0.7f) {
        sizeScale = 0.7f;
    } else if (sizeScale > 1.8f) {
        sizeScale = 1.8f;
    }

    const float scaledSize = style.sparkleSize * sizeScale;
    const C3Vector& eye = CWorldScene::s_activeWorldView;
    const int kSegments = 8;
    const float kRing1 = 0.32f;
    const float kRing2 = 1.0f;
    const float kShoulder = 0.45f;

    for (int i = 0; i < count; i++) {
        const Sparkle& sp = sparkles[i];
        const float lifeT = sp.life > 0.001f ? sp.age / sp.life : 1.0f;

        const float kIn = 0.15f;
        const float kOut = 0.45f;
        float env = 1.0f;

        if (lifeT < kIn) {
            env = lifeT / kIn;
        } else if (lifeT > 1.0f - kOut) {
            env = (1.0f - lifeT) / kOut;
        }

        env = Clamp01(env);

        const float twinkle = 0.5f + 0.5f * sinf(sp.twinkle);
        const float alpha = style.sparkleAlpha * env * twinkle * alphaScale;

        if (alpha <= 0.003f) {
            continue;
        }

        const C3Vector world(pos.x + sp.pos.x, pos.y + sp.pos.y, pos.z + sp.pos.z);

        float f[3] = { world.x - eye.x, world.y - eye.y, world.z - eye.z };
        float flen = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);

        if (flen < 1e-4f) {
            f[0] = 0.0f;
            f[1] = 1.0f;
            f[2] = 0.0f;
            flen = 1.0f;
        }

        f[0] /= flen;
        f[1] /= flen;
        f[2] /= flen;

        float r[3] = { -f[1], f[0], 0.0f };
        float rlen = sqrtf(r[0] * r[0] + r[1] * r[1]);

        if (rlen < 1e-4f) {
            r[0] = 1.0f;
            r[1] = 0.0f;
            r[2] = 0.0f;
            rlen = 1.0f;
        }

        r[0] /= rlen;
        r[1] /= rlen;
        r[2] /= rlen;

        float u[3] = {
            f[1] * r[2] - f[2] * r[1],
            f[2] * r[0] - f[0] * r[2],
            f[0] * r[1] - f[1] * r[0],
        };

        const float minDistSize = 0.0022f * flen;
        const float baseSize = scaledSize > minDistSize ? scaledSize : minDistSize;
        const float size = baseSize * (0.85f + 0.15f * twinkle);

        for (int k = 0; k < 3; k++) {
            r[k] *= size;
            u[k] *= size;
        }

        const CImVector core = PackTint(alpha, rgb, 0.45f);
        const CImVector shoulder = PackTint(alpha * kShoulder, rgb, 0.15f);
        const CImVector rim = PackColor(0.0f, rgb);

        const int centre = AddVertex(world, core);

        if (centre < 0) {
            return;
        }

        int mid[kSegments];
        int edge[kSegments];

        for (int s = 0; s < kSegments; s++) {
            const float dx = r[0] * kCos[s] + u[0] * kSin[s];
            const float dy = r[1] * kCos[s] + u[1] * kSin[s];
            const float dz = r[2] * kCos[s] + u[2] * kSin[s];
            mid[s] = AddVertex(C3Vector(world.x + dx * kRing1, world.y + dy * kRing1, world.z + dz * kRing1), shoulder);
            edge[s] = AddVertex(C3Vector(world.x + dx * kRing2, world.y + dy * kRing2, world.z + dz * kRing2), rim);
        }

        for (int s = 0; s < kSegments; s++) {
            const int n = (s + 1) % kSegments;
            AddTriangle(centre, mid[s], mid[n]);
            AddTriangle(mid[s], edge[s], edge[n]);
            AddTriangle(mid[s], edge[n], mid[n]);
        }
    }
}

void FlushBatch(bool& statePushed, bool throughWalls) {
    if (!s_indexCount) {
        return;
    }

    if (!statePushed) {
        g_theGxDevicePtr->RsPush();

        GxRsSet(GxRs_BlendingMode, GxBlend_Add);
        GxUpdateAlphaRef(GxRs_AlphaRef);
        GxRsSet(GxRs_ColorWrite, 15);
        GxRsSet(GxRs_Lighting, 0);
        GxRsSet(GxRs_Fog, 0);
        GxRsSet(GxRs_Culling, 0);
        GxRsSet(GxRs_DepthWrite, 0);
        GxRsSet(GxRs_DepthTest, throughWalls ? 0 : 1);
        GxRsSet(GxRs_DepthFunc, GxCmp_LEqual);
        GxRsSet(GxRs_Texture0, 0);
        GxRsSet(GxRs_Texture1, 0);

        C44Matrix world;
        world.Translate(C3Vector(-CWorldScene::s_activeWorldView.x, -CWorldScene::s_activeWorldView.y, -CWorldScene::s_activeWorldView.z));
        g_theGxDevicePtr->XformPushAndSet(GxXform_World, world);
        statePushed = true;
    }

    GxPrimVertexPtr(static_cast<uint32_t>(s_vertexCount), &s_vertices[0].p, sizeof(CGxVertexPC), nullptr, 0, &s_vertices[0].c, sizeof(CGxVertexPC), nullptr, 0, nullptr, 0);
    GxPrimIndexPtr(static_cast<uint32_t>(s_indexCount), s_indices);

    CGxBatch batch;
    batch.m_primType = GxPrim_Triangles;
    batch.m_start = 0;
    batch.m_count = static_cast<uint32_t>(s_indexCount);
    batch.m_minIndex = 0;
    batch.m_maxIndex = static_cast<uint16_t>(s_vertexCount - 1);
    g_theGxDevicePtr->Draw(&batch, 1);

    s_vertexCount = 0;
    s_indexCount = 0;
}

} // namespace

// --- public interface -----------------------------------------------------------------------

void LootBeamRegisterCVars() {
    s_cvEnabled = CVar::Register("LootBeam", "Show a beam of light over every lootable corpse", 0x10, "0", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvGatherEnabled = CVar::Register("GatherBeam", "Show a tall beam of light over herbs, ores and chests", 0x10, "0", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvLootColor = CVar::Register("LootBeamLootColor", "Tint beams by known highest loot quality", 0x10, "1", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvThroughWalls = CVar::Register("LootBeamThroughWalls", "Draw beams through terrain and walls", 0x10, "0", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvHeight = CVar::Register("LootBeamHeight", "How far the loot beam rises above the corpse, in yards", 0x10, "6.5", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvWidth = CVar::Register("LootBeamWidth", "Half-width of the loot beam at its base, in yards", 0x10, "0.65", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvGatherHeight = CVar::Register("GatherBeamHeight", "How far the gather/chest beam rises above the object, in yards", 0x10, "54", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvGatherWidth = CVar::Register("GatherBeamWidth", "Half-width of the gather/chest beam at its base, in yards", 0x10, "2.0", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvAlpha = CVar::Register("LootBeamAlpha", "Opacity of the beam along its length, 0..1", 0x10, "0.65", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvMaxDistance = CVar::Register("LootBeamMaxDistance", "Ignore objects farther than this many yards (200 = unlimited)", 0x10, "200", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvMinQuality = CVar::Register("LootBeamMinQuality", "Hide corpse beams below this loot tier: 0 currency..8 heirloom", 0x10, "0", nullptr, CATEGORY_GAME, false, nullptr, false);
    s_cvSparkleCount = CVar::Register("LootBeamSparkleCount", "Sparkle motes per beam, 0..32 (0 = off)", 0x10, "32", nullptr, CATEGORY_GAME, false, nullptr, false);
}

void LootBeamUpdate(float elapsedSec) {
    BeamStyle style;
    ReadStyle(style);

    const uint32_t mapId = ClntObjMgrGetMapID();

    if ((!style.enabled && !style.gatherEnabled) || !ClntObjMgrGetActivePlayer().m_guid || !ClntObjMgrGetCurrent()) {
        s_trackedCount = 0;
        s_visibleCount = 0;
        s_lastMapId = mapId;
        return;
    }

    s_phase += elapsedSec * kPulseSpeed * kTwoPi;
    s_phase = fmodf(s_phase, kTwoPi);

    if (mapId != s_lastMapId) {
        s_lastMapId = mapId;
        s_trackedCount = 0;
        s_visibleCount = 0;
        s_lootGuid = 0;
        s_lootTier = -1;
    }

    for (int i = 0; i < s_trackedCount; i++) {
        s_beacons[i].seen = false;
    }

    ClntObjMgrEnumVisibleObjects(LootBeamEnumProc, &style);
    ScanLoot(style);
    UpdateFade(elapsedSec, style);
}

void LootBeamRender() {
    if (!s_visibleCount || !g_theGxDevicePtr || !g_theGxDevicePtr->m_context) {
        return;
    }

    BeamStyle style;
    ReadStyle(style);

    if (!style.enabled && !style.gatherEnabled) {
        return;
    }

    float vpW = 0.0f;
    float vpH = 0.0f;
    WindowSize(vpW, vpH);
    C44Matrix projection;
    GxXformProjection(projection);
    const float projScaleX = fabsf(projection.a0) * 0.5f * vpW;
    const float projScaleY = fabsf(projection.b1) * 0.5f * vpH;

    const float pulseScale = 1.0f - 0.5f * kPulseDepth * (1.0f - sinf(s_phase));

    s_vertexCount = 0;
    s_indexCount = 0;
    bool statePushed = false;

    for (int i = 0; i < s_trackedCount; i++) {
        const Beacon& beacon = s_beacons[i];

        if (beacon.fade <= 0.001f) {
            continue;
        }

        float rgb[3] = { style.color[0], style.color[1], style.color[2] };

        if (beacon.kind == kBeaconCorpse) {
            const int tier = beacon.tier;

            if (style.lootColor && tier >= 0 && tier < kTierCount) {
                if (tier < style.minTier) {
                    continue;
                }

                TierColor(tier, rgb);
            }
        } else if (beacon.kind == kBeaconChest && style.lootColor && beacon.tier >= 0 && beacon.tier < kTierCount) {
            TierColor(beacon.tier, rgb);
        } else {
            GatherColor(beacon.kind, rgb);
        }

        float lo = 0.0f;
        float height = 0.0f;
        float width = 0.0f;
        BeamMetricsForKind(beacon.kind, style, lo, height, width);
        const float hi = height > lo + 0.1f ? height : lo + 0.1f;
        const C3Vector centre(beacon.pos.x, beacon.pos.y, beacon.pos.z + 0.5f * (lo + hi));
        const float radius = 0.5f * (hi - lo) + width + 0.5f;

        if (CWorldScene::s_clipFrustum.Cull(centre, radius) == WorldCull_outside) {
            continue;
        }

        if (s_vertexCount + kMaxBeaconVertices > kBatchMaxVertices || s_indexCount + kMaxBeaconIndices > kBatchMaxIndices) {
            FlushBatch(statePushed, style.throughWalls);
        }

        const float alphaScale = pulseScale * beacon.fade;

        if (height > 0.01f) {
            QueueBeamColumn(beacon.pos, lo, height, width, style, projScaleX, projScaleY, alphaScale, rgb);
        }

        if (style.sparkleCount > 0) {
            QueueSparkles(beacon.pos, height, width, beacon.sparkles, style.sparkleCount, style, alphaScale, rgb);
        }
    }

    FlushBatch(statePushed, style.throughWalls);

    if (statePushed) {
        GxXformPop(GxXform_World);
        g_theGxDevicePtr->RsPop();
    }
}
