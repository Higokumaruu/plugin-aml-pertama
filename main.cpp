// ============================================================================
//  Jutsu Pack v0.4 - Plugin AML untuk GTA San Andreas Android (ARM64)
//  Author  : Higokumaruu
//  Package : net.higokumaruu.jutsupack
//  Repo    : Higokumaruu/plugin-aml-pertama
//
//  Ringkasan Revisi v0.4:
//  1. Perbaikan Bug Kamui Tenggelam & Analog Macet:
//     - Tidak lagi mematikan kolisi secara global.
//     - Hybrid Normal-Filter pada CColPoint: lantai/tangga/ramp (normal.z > 0.50
//       dan titik kontak di bawah pinggang CJ) tetap solid sehingga bIsStanding
//       tetap terjaga alami oleh engine dan kontrol analog tetap responsif.
//     - Kolisi dinding, pagar, pintu, tiang, dan bagian atas pagar/tembok
//       dibuang agar CJ dapat menembus lurus (fitur tembus utama Obito).
//     - Kolisi dinamis dengan Peds & Kendaraan dimatikan dua arah saat Kamui ON.
//     - Jangkar ketinggian anti-tenggelam memakai CWorld::FindGroundZFor3DCoord
//       + gLastSafeZ (mode hampa / noclip lantai pada interior kosong/void).
//  2. Kamui Satu Arah (Menyerang Peds Tetap Aktif):
//     - GenerateDamageEvent & ComputeDamageResponse hanya memblokir damage ke CJ.
//     - FireInstantHit menandai gPlayerFiringDepth agar raycast/peluru CJ tidak
//       pernah difilter, sementara serangan/peluru/ledakan musuh ke CJ diabaikan.
//  3. Stabilitas Transisi Kamui ON -> OFF:
//     - Koreksi posisi Z aman ke permukaan tanah jika dinonaktifkan dekat lantai
//       rendah + reset state internal + grace frame 2 frame + debounce 0.06 detik.
//  4. Pembersihan Kode (Dead Code Removal):
//     - Menghapus sisa CAnimManager yang tidak terpakai, variabel duplikat, dan
//       log probe brute-force (KAMUI_VTV/COL/RAY/DMG) yang sudah terverifikasi.
//     - Menyatukan seluruh konfigurasi & UI dalam JUMLAH_JUTSU = 4 (SHN, SNR,
//       KTN, KMU) dengan WindowManager (FLAG_SPLIT_TOUCH) + fallback FrameLayout.
// ============================================================================

#include "mod/amlmod.h"
#include <android/log.h>
#include <jni.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

MYMOD(net.higokumaruu.jutsupack, Jutsu Pack, 0.4, Higokumaruu)

// ----------------------------------------------------------------------------
// Logging
// ----------------------------------------------------------------------------
#define LOG_TAG "JutsuPack"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

// ----------------------------------------------------------------------------
// Konfigurasi Opsional Offset Struct (Default 0 = aman lintas versi APK)
// Aktifkan (1) HANYA jika kamu sudah memverifikasi offset pasti untuk
// libGTASA.so ARM64 yang terpasang di perangkatmu.
// ----------------------------------------------------------------------------
#define ENABLE_MANUAL_BISSTANDING   0
#define OFF_CPED_PEDFLAGS           0x000  // TODO: isi offset terverifikasi jika ENABLE_MANUAL_BISSTANDING=1
#define MASK_PEDFLAG_ISSTANDING     0x001  // TODO: isi bitmask bIsStanding yang tepat

#define ENABLE_MANUAL_MOVESPEED_Z   0
#define OFF_CPHYS_MOVESPEED_Z       0x000  // TODO: isi offset m_vecMoveSpeed.z jika ENABLE_MANUAL_MOVESPEED_Z=1

// ----------------------------------------------------------------------------
// Konstanta Sistem Jutsu & Kamui
// ----------------------------------------------------------------------------
#define JUMLAH_JUTSU                4
#define JUTSU_SHN                   0  // Shunshin (teleportasi arah hadap)
#define JUTSU_SNR                   1  // Shinra Tensei (tolakan radial)
#define JUTSU_KTN                   2  // Katon (ledakan berantai ke depan)
#define JUTSU_KMU                   3  // Kamui Obito (toggle ON/OFF murni)

static const char* kJutsuLabel[JUMLAH_JUTSU] = { "SHN", "SNR", "KTN", "KMU" };

// Parameter filter hibrida Kamui (terukur dari pusat pelvis CJ ~ groundZ + 1.0f)
static constexpr float  KAMUI_NORMAL_FLOOR_MIN_Z = 0.50f;  // ~cos(60 deg): lantai/tangga/ramp tetap solid
static constexpr float  KAMUI_POINT_MAX_REL_Z    = -0.15f; // titik kontak di atas pinggang/pagar dibuang
static constexpr float  KAMUI_PELVIS_HEIGHT      = 1.00f;  // tinggi normal pusat CJ di atas lantai
static constexpr float  KAMUI_SINK_TOLERANCE     = 0.15f;  // ambang koreksi tenggelam
static constexpr float  KAMUI_GROUND_PROBE_UP    = 0.50f;  // offset atas untuk FindGroundZ (hindari atap)
static constexpr double KAMUI_DEBOUNCE_SEC       = 0.06;   // cegah double-tap ON/OFF

// Parameter default Jutsu tambahan
static constexpr float  SHUNSHIN_DISTANCE        = 12.0f;
static constexpr float  KATON_STEP_DIST          = 4.5f;
static constexpr int    KATON_CHAIN_COUNT        = 4;
static constexpr float  SHINRA_RADIUS            = 6.0f;

// Android UI / WindowManager constants
static constexpr int WM_TYPE_APPLICATION_PANEL   = 1000;
static constexpr int WM_FLAG_NOT_FOCUSABLE       = 0x00000008;
static constexpr int WM_FLAG_NOT_TOUCH_MODAL     = 0x00000020;
static constexpr int WM_FLAG_LAYOUT_IN_SCREEN    = 0x00000100;
static constexpr int WM_FLAG_SPLIT_TOUCH         = 0x00800000; // dukungan 3+ jari independen
static constexpr int PIXEL_FORMAT_TRANSLUCENT    = -3;
static constexpr int GRAVITY_TOP_LEFT            = 0x33;       // TOP | LEFT
static constexpr int GRAVITY_CENTER              = 17;

static constexpr int COLOR_BTN_OFF               = 0x991E1E24;
static constexpr int COLOR_BTN_KAMUI_ON          = 0xCCBF1B1B; // merah Sharingan saat Kamui aktif
static constexpr int COLOR_BTN_DRAG              = 0xCC8A5A00; // kuning/oranye saat ModeGeser aktif
static constexpr int COLOR_TEXT_WHITE            = 0xFFFFFFFF;

static constexpr int DEFAULT_BTN_W               = 110;
static constexpr int DEFAULT_BTN_H               = 110;
static constexpr int MAX_TOUCH_POINTERS          = 16;

// ----------------------------------------------------------------------------
// Struktur Dasar GTA SA (Layout Identik & Terverifikasi 64-bit)
// ----------------------------------------------------------------------------
struct CVector {
    float x;
    float y;
    float z;
};

struct CMatrix {
    CVector  right; uint32_t flags; // 0x00
    CVector  up;    uint32_t pad1;  // 0x10
    CVector  at;    uint32_t pad2;  // 0x20
    CVector  pos;   uint32_t pad3;  // 0x30
};
static_assert(sizeof(CMatrix) == 0x40, "Ukuran CMatrix harus 0x40 byte");

struct CSimpleTransform {
    CVector m_vPosn;    // 0x00
    float   m_fHeading; // 0x0C
};
static_assert(sizeof(CSimpleTransform) == 0x10, "Ukuran CSimpleTransform harus 0x10 byte");

// CColPoint tidak memuat pointer sehingga ukurannya tetap 0x2C (44 byte) pada ARM64
struct CColPoint {
    CVector  m_vecPoint;      // 0x00
    float    m_fFieldC;       // 0x0C
    CVector  m_vecNormal;     // 0x10
    float    m_fField1C;      // 0x1C
    uint8_t  m_nSurfaceTypeA; // 0x20
    uint8_t  m_nPieceTypeA;   // 0x21
    uint8_t  m_nLightingA;    // 0x22
    uint8_t  m_nSurfaceTypeB; // 0x23
    uint8_t  m_nPieceTypeB;   // 0x24
    uint8_t  m_nLightingB;    // 0x25
    uint16_t m_nPad;          // 0x26
    float    m_fDepth;        // 0x28
};
static_assert(sizeof(CColPoint) == 0x2C, "Ukuran CColPoint harus 0x2C byte");

// Offset CPlaceable pada ARM64:
// +0x00 vtable (8B), +0x08 CSimpleTransform (16B), +0x18 CMatrix* (8B)
static constexpr size_t OFF_CPLACEABLE_SIMPLE_POS = 0x08;
static constexpr size_t OFF_CPLACEABLE_MATRIX_PTR = 0x18;

// ----------------------------------------------------------------------------
// State Global
// ----------------------------------------------------------------------------
static void*     gLibGTASA            = nullptr;
static bool      gKamuiActive         = false;
static bool      gHasSafeZ            = false;
static float     gLastSafeZ           = 0.0f;
static int       gTransitionGrace     = 0;
static int       gPlayerFiringDepth   = 0;
static double    gLastKamuiToggleTime = 0.0;

static int       gModeGeser           = 0;
static int       gBtnX[JUMLAH_JUTSU]  = { 1500, 1630, 1500, 1630 };
static int       gBtnY[JUMLAH_JUTSU]  = {  520,  520,  650,  650 };
static int       gBtnW[JUMLAH_JUTSU]  = { DEFAULT_BTN_W, DEFAULT_BTN_W, DEFAULT_BTN_W, DEFAULT_BTN_W };
static int       gBtnH[JUMLAH_JUTSU]  = { DEFAULT_BTN_H, DEFAULT_BTN_H, DEFAULT_BTN_H, DEFAULT_BTN_H };
static int       gPointerOwner[MAX_TOUCH_POINTERS];

static bool      gUICreated           = false;
static bool      gUsingWindowManager  = false;
static bool      gPendingUISync       = false;
static bool      gPendingConfigSave   = false;
static int       gLastSyncedKamui     = -1;
static int       gLastSyncedDrag      = -1;

static jobject   gActivityGlobal      = nullptr;
static jobject   gWindowManagerGlobal = nullptr;
static jobject   gBtnView[JUMLAH_JUTSU]       = { nullptr, nullptr, nullptr, nullptr };
static jobject   gBtnParams[JUMLAH_JUTSU]     = { nullptr, nullptr, nullptr, nullptr };

// Whitelist vtable entitas dinamis (ped & kendaraan) -> alamat sudah ditambah +0x10 (Itanium ABI)
static constexpr int MAX_VTV_ENTRIES = 24;
static uintptr_t gDynamicVtables[MAX_VTV_ENTRIES];
static int       gDynamicVtableCount = 0;

// ----------------------------------------------------------------------------
// Pointer Fungsi Engine (diverifikasi saat OnModLoad)
// ----------------------------------------------------------------------------
typedef void*   (*FnFindPlayerPed)(int playerId);
typedef void*   (*FnFindPlayerVehicle)(int playerId, bool includeRemote);
typedef CVector (*FnFindPlayerCoors)(int playerId);
typedef float   (*FnFindPlayerHeading)(int playerId);
typedef float   (*FnFindGroundZFor3DCoord)(float x, float y, float z, bool* outFound, void** outEntity);
typedef void    (*FnAddExplosion8)(void* victim, void* creator, int type, CVector pos, uint32_t lifetime, bool sound, float shake, bool vis);
typedef void    (*FnAddExplosion9)(void* victim, void* creator, int type, CVector pos, uint32_t lifetime, bool sound, float shake, bool vis, bool noDamage);
typedef JNIEnv* (*FnNVEventGetJNIEnv)(void);

static FnFindPlayerPed         gFnFindPlayerPed       = nullptr;
static FnFindPlayerVehicle     gFnFindPlayerVehicle   = nullptr;
static FnFindPlayerCoors       gFnFindPlayerCoors     = nullptr;
static FnFindPlayerHeading     gFnFindPlayerHeading   = nullptr;
static FnFindGroundZFor3DCoord gFnFindGroundZ         = nullptr;
static FnAddExplosion8         gFnAddExplosion8       = nullptr;
static FnAddExplosion9         gFnAddExplosion9       = nullptr;
static FnNVEventGetJNIEnv      gFnNVEventGetJNIEnv    = nullptr;

// Pointer fungsi asli (trampoline) dari AML hook
typedef int32_t (*FnProcessEntityCollision)(void* self, void* other, CColPoint* colPoints);
typedef void    (*FnApplyMoveForce)(void* self, CVector force);
typedef bool    (*FnProcessLineOfSight)(const CVector* start, const CVector* end, CColPoint* outCol, void** outEntity,
                                        bool checkBuildings, bool checkVehicles, bool checkPeds, bool checkObjects,
                                        bool checkDummies, bool seeThrough, bool ignoreSomeObjects, bool shootThrough);
typedef bool    (*FnFireInstantHit)(void* selfWeapon, void* owner, CVector* start, CVector* end,
                                    void* targetEntity, CVector* origin, CVector* targetPos, bool arg7, bool arg8);
typedef void    (*FnGenerateDamageEvent)(void* victim, void* creator, int weaponType, int damageFactor, int pedPiece, int direction);
typedef void    (*FnComputeDamageResponse)(void* selfCalc, void* ped, void* damageResponse, bool speak);
typedef void    (*FnProcessControl)(void* self);
typedef void    (*FnGameProcess)(void);
typedef void    (*FnAndTouchEvent)(int type, int pointerId, int posX, int posY);

static FnProcessEntityCollision gOrigPedProcessCol       = nullptr;
static FnProcessEntityCollision gOrigPhysProcessCol      = nullptr;
static FnProcessEntityCollision gOrigAutoProcessCol      = nullptr;
static FnProcessEntityCollision gOrigBikeProcessCol      = nullptr;
static FnProcessEntityCollision gOrigMonsterProcessCol   = nullptr;
static FnProcessEntityCollision gOrigTrailerProcessCol   = nullptr;
static FnApplyMoveForce         gOrigPhysApplyMoveForce  = nullptr;
static FnProcessLineOfSight     gOrigProcessLineOfSight  = nullptr;
static FnFireInstantHit         gOrigFireInstantHit      = nullptr;
static FnGenerateDamageEvent    gOrigGenerateDamageEvent = nullptr;
static FnComputeDamageResponse  gOrigComputeDamageResp   = nullptr;
static FnProcessControl         gOrigPlayerProcControl   = nullptr;
static FnGameProcess            gOrigGameProcess         = nullptr;
static FnAndTouchEvent          gOrigAndTouchEvent       = nullptr;

// ----------------------------------------------------------------------------
// Utility Waktu, Simbol & Whitelist VTable
// ----------------------------------------------------------------------------
static double NowSec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static uintptr_t ResolveSym(const char* sym) {
    if (!gLibGTASA || !aml || !sym) return 0;
    return (uintptr_t)aml->GetSym(gLibGTASA, sym);
}

static bool SafeHookSym(const char* sym, void* hookFn, void** origFn) {
    uintptr_t addr = ResolveSym(sym);
    if (addr == 0) {
        LOGW("Simbol tidak ditemukan (dilewati): %s", sym);
        return false;
    }
    aml->Hook((void*)addr, hookFn, origFn);
    LOGI("Hook OK: %s @ 0x%llX", sym, (unsigned long long)addr);
    return true;
}

static void RegisterDynamicVtable(const char* sym) {
    if (gDynamicVtableCount >= MAX_VTV_ENTRIES) return;
    uintptr_t vtv = ResolveSym(sym);
    if (vtv == 0) return;
    // Itanium C++ ABI ARM64: vptr objek menunjuk ke (_ZTV + 2 * sizeof(void*)) = +0x10
    uintptr_t targetVptr = vtv + (2 * sizeof(void*));
    for (int i = 0; i < gDynamicVtableCount; ++i) {
        if (gDynamicVtables[i] == targetVptr) return;
    }
    gDynamicVtables[gDynamicVtableCount++] = targetVptr;
}

static void InitDynamicVtableWhitelist(void) {
    gDynamicVtableCount = 0;
    // Simbol inti yang sudah terverifikasi
    RegisterDynamicVtable("_ZTV4CPed");
    RegisterDynamicVtable("_ZTV8CVehicle");
    // Subclass ped & kendaraan (didaftarkan otomatis jika tersedia di libGTASA.so)
    RegisterDynamicVtable("_ZTV10CPlayerPed");
    RegisterDynamicVtable("_ZTV7CCopPed");
    RegisterDynamicVtable("_ZTV8CGangPed");
    RegisterDynamicVtable("_ZTV12CCivilianPed");
    RegisterDynamicVtable("_ZTV13CEmergencyPed");
    RegisterDynamicVtable("_ZTV11CAutomobile");
    RegisterDynamicVtable("_ZTV5CBike");
    RegisterDynamicVtable("_ZTV4CBMX");
    RegisterDynamicVtable("_ZTV11CQuadBike");
    RegisterDynamicVtable("_ZTV13CMonsterTruck");
    RegisterDynamicVtable("_ZTV8CTrailer");
    RegisterDynamicVtable("_ZTV5CBoat");
    RegisterDynamicVtable("_ZTV6CPlane");
    RegisterDynamicVtable("_ZTV5CHeli");
    RegisterDynamicVtable("_ZTV6CTrain");
    LOGI("Whitelist vtable dinamis aktif: %d entri", gDynamicVtableCount);
}

static bool IsDynamicEntity(const void* ent) {
    if (!ent) return false;
    uintptr_t vptr = *reinterpret_cast<const uintptr_t*>(ent);
    for (int i = 0; i < gDynamicVtableCount; ++i) {
        if (gDynamicVtables[i] == vptr) return true;
    }
    return false;
}

static void* GetPlayerPedSafe(void) {
    if (!gFnFindPlayerPed) return nullptr;
    return gFnFindPlayerPed(-1);
}

static bool IsValidCoord(const CVector& v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z) &&
           fabsf(v.x) < 10000.0f && fabsf(v.y) < 10000.0f && fabsf(v.z) < 5000.0f;
}

static bool GetEntityPosSafe(void* ent, CVector* outPos) {
    if (!ent || !outPos) return false;
    uintptr_t base = reinterpret_cast<uintptr_t>(ent);
    CMatrix* mat = *reinterpret_cast<CMatrix**>(base + OFF_CPLACEABLE_MATRIX_PTR);
    CVector candidate = { 0.0f, 0.0f, 0.0f };
    if (mat != nullptr) {
        candidate = mat->pos;
    } else {
        candidate = *reinterpret_cast<CVector*>(base + OFF_CPLACEABLE_SIMPLE_POS);
    }

    if (!IsValidCoord(candidate)) return false;

    // Validasi silang terhadap FindPlayerCoors saat entitas adalah CJ
    if (gFnFindPlayerCoors && ent == GetPlayerPedSafe()) {
        CVector ref = gFnFindPlayerCoors(-1);
        if (IsValidCoord(ref)) {
            float dx = candidate.x - ref.x;
            float dy = candidate.y - ref.y;
            float dz = candidate.z - ref.z;
            if ((dx * dx + dy * dy + dz * dz) > 4.0f) {
                *outPos = ref;
                return false;
            }
        }
    }

    *outPos = candidate;
    return true;
}

static bool SetEntityPosSafe(void* ent, const CVector& newPos) {
    if (!ent || !IsValidCoord(newPos)) return false;

    // Pastikan layout CPlaceable sesuai sebelum menulis memori langsung
    CVector verifyPos;
    if (!GetEntityPosSafe(ent, &verifyPos)) return false;

    uintptr_t base = reinterpret_cast<uintptr_t>(ent);
    CMatrix* mat = *reinterpret_cast<CMatrix**>(base + OFF_CPLACEABLE_MATRIX_PTR);
    if (mat != nullptr) {
        mat->pos = newPos;
    } else {
        *reinterpret_cast<CVector*>(base + OFF_CPLACEABLE_SIMPLE_POS) = newPos;
    }

#if ENABLE_MANUAL_MOVESPEED_Z
    float* vz = reinterpret_cast<float*>(base + OFF_CPHYS_MOVESPEED_Z);
    if (isfinite(*vz) && *vz < 0.0f) {
        *vz = 0.0f;
    }
#endif
    return true;
}

static bool SetEntityPosZSafe(void* ent, float newZ) {
    CVector pos;
    if (!GetEntityPosSafe(ent, &pos)) return false;
    pos.z = newZ;
    return SetEntityPosSafe(ent, pos);
}

// ----------------------------------------------------------------------------
// Config JutsuPack.ini (Standar C I/O — tanpa dependensi mod/config.cpp)
// ----------------------------------------------------------------------------
static void GetConfigFilePath(char* outBuf, size_t outSize) {
    const char* cfgDir = (aml != nullptr) ? aml->GetConfigPath() : nullptr;
    if (cfgDir && cfgDir[0] != '\0') {
        size_t len = strlen(cfgDir);
        if (cfgDir[len - 1] == '/') {
            snprintf(outBuf, outSize, "%sJutsuPack.ini", cfgDir);
        } else {
            snprintf(outBuf, outSize, "%s/JutsuPack.ini", cfgDir);
        }
    } else {
        snprintf(outBuf, outSize, "/sdcard/Android/data/com.rockstargames.gtasa/files/JutsuPack.ini");
    }
}

static void LoadConfig(void) {
    char path[512];
    GetConfigFilePath(path, sizeof(path));
    FILE* f = fopen(path, "r");
    if (!f) {
        LOGI("Config belum ada, memakai nilai default: %s", path);
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        int val = 0;
        if (sscanf(line, "ModeGeser=%d", &val) == 1) {
            gModeGeser = (val != 0) ? 1 : 0;
            continue;
        }
        int idx = -1;
        if (sscanf(line, "Btn%dX=%d", &idx, &val) == 2 && idx >= 0 && idx < JUMLAH_JUTSU) {
            gBtnX[idx] = val;
        } else if (sscanf(line, "Btn%dY=%d", &idx, &val) == 2 && idx >= 0 && idx < JUMLAH_JUTSU) {
            gBtnY[idx] = val;
        } else if (sscanf(line, "Btn%dW=%d", &idx, &val) == 2 && idx >= 0 && idx < JUMLAH_JUTSU && val >= 48) {
            gBtnW[idx] = val;
        } else if (sscanf(line, "Btn%dH=%d", &idx, &val) == 2 && idx >= 0 && idx < JUMLAH_JUTSU && val >= 48) {
            gBtnH[idx] = val;
        }
    }
    fclose(f);
    LOGI("Config dimuat dari %s (ModeGeser=%d)", path, gModeGeser);
}

static void SaveConfig(void) {
    char path[512];
    GetConfigFilePath(path, sizeof(path));
    FILE* f = fopen(path, "w");
    if (!f) {
        LOGW("Gagal menyimpan config ke %s", path);
        return;
    }
    fprintf(f, "[JutsuPack]\n");
    fprintf(f, "JumlahJutsu=%d\n", JUMLAH_JUTSU);
    fprintf(f, "ModeGeser=%d\n", gModeGeser);
    for (int i = 0; i < JUMLAH_JUTSU; ++i) {
        fprintf(f, "Btn%dX=%d\n", i, gBtnX[i]);
        fprintf(f, "Btn%dY=%d\n", i, gBtnY[i]);
        fprintf(f, "Btn%dW=%d\n", i, gBtnW[i]);
        fprintf(f, "Btn%dH=%d\n", i, gBtnH[i]);
    }
    fclose(f);
    LOGI("Config disimpan ke %s", path);
}

// ----------------------------------------------------------------------------
// Logika Inti Kamui: Hybrid Normal-Filter + GroundZ Anchor + Transisi Aman
// ----------------------------------------------------------------------------
static int32_t FilterWallColPoints(void* player, CColPoint* colPoints, int32_t count) {
    if (!colPoints || count <= 0) return 0;

    CVector pPos;
    bool havePos = GetEntityPosSafe(player, &pPos);
    if (!havePos && gFnFindPlayerCoors) {
        pPos = gFnFindPlayerCoors(-1);
        havePos = IsValidCoord(pPos);
    }

    int32_t kept = 0;
    for (int32_t i = 0; i < count; ++i) {
        const CColPoint& cp = colPoints[i];
        // Pertahankan HANYA permukaan lantai / tangga / ramp yang menghadap ke atas (+Z)
        bool isWalkableNormal = (cp.m_vecNormal.z > KAMUI_NORMAL_FLOOR_MIN_Z);
        // Buang bagian atas pagar/tembok/kap mobil setinggi pinggang atau lebih tinggi
        bool isBelowWaist = (!havePos) || (cp.m_vecPoint.z < (pPos.z + KAMUI_POINT_MAX_REL_Z));

        if (isWalkableNormal && isBelowWaist) {
            if (kept != i) {
                colPoints[kept] = cp;
            }
            ++kept;
        }
    }
    return kept;
}

static void UpdateKamuiGroundAnchor(void* player) {
    if (!player || !gFnFindGroundZ) return;

    CVector pos;
    if (!GetEntityPosSafe(player, &pos)) return;

    bool found = false;
    void* groundEntity = nullptr;
    // Probe dimulai sedikit di atas pelvis agar tidak salah menangkap atap gedung di atas kepala
    float groundZ = gFnFindGroundZ(pos.x, pos.y, pos.z + KAMUI_GROUND_PROBE_UP, &found, &groundEntity);

    if (found && isfinite(groundZ) && groundZ > -200.0f && groundZ < 4000.0f) {
        float minPelvisZ = groundZ + KAMUI_PELVIS_HEIGHT;
        if (pos.z < minPelvisZ - KAMUI_SINK_TOLERANCE) {
            // CJ mulai tenggelam ke lantai/seam -> angkat kembali ke permukaan lantai
            SetEntityPosZSafe(player, minPelvisZ);
            gLastSafeZ = minPelvisZ;
            gHasSafeZ = true;
        } else if (pos.z <= minPelvisZ + 1.5f) {
            // Posisi normal berjalan di atas lantai
            gLastSafeZ = pos.z;
            gHasSafeZ = true;
        }
        // Jika pos.z jauh di atas groundZ (lompat/jatuh dari atap), biarkan turun alami (fall damage diblokir)
    } else if (gHasSafeZ) {
        // Mode hampa (void / interior gedung tanpa kolisi lantai): tahan CJ agar tidak jatuh ke Blue Hell
        if (pos.z < gLastSafeZ - 0.10f) {
            SetEntityPosZSafe(player, gLastSafeZ);
        }
    }

#if ENABLE_MANUAL_BISSTANDING
    if (OFF_CPED_PEDFLAGS != 0 && MASK_PEDFLAG_ISSTANDING != 0) {
        uint8_t* flags = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(player) + OFF_CPED_PEDFLAGS);
        *flags |= static_cast<uint8_t>(MASK_PEDFLAG_ISSTANDING);
    }
#endif
}

static void SetKamuiActive(bool enable) {
    if (gKamuiActive == enable) return;

    void* player = GetPlayerPedSafe();
    if (enable) {
        gKamuiActive = true;
        gTransitionGrace = 0;
        gPlayerFiringDepth = 0;
        CVector pos;
        if (player && GetEntityPosSafe(player, &pos)) {
            gLastSafeZ = pos.z;
            gHasSafeZ = true;
        } else {
            gHasSafeZ = false;
        }
        LOGI("Kamui: ON (Phasing hibrida + kebal satu arah aktif)");
    } else {
        // Transisi ON -> OFF yang stabil agar CJ tidak langsung tersangkut di bawah tanah
        gKamuiActive = false;
        gPlayerFiringDepth = 0;
        gTransitionGrace = 2;
        if (player && gFnFindGroundZ) {
            CVector pos;
            if (GetEntityPosSafe(player, &pos)) {
                bool found = false;
                void* groundEnt = nullptr;
                float groundZ = gFnFindGroundZ(pos.x, pos.y, pos.z + 1.0f, &found, &groundEnt);
                if (found && isfinite(groundZ) && pos.z < groundZ + KAMUI_PELVIS_HEIGHT - 0.15f) {
                    SetEntityPosZSafe(player, groundZ + KAMUI_PELVIS_HEIGHT);
                }
            }
        }
        gHasSafeZ = false;
        LOGI("Kamui: OFF (Kolisi normal dipulihkan)");
    }
    gPendingUISync = true;
}

static void ToggleKamui(void) {
    double now = NowSec();
    if ((now - gLastKamuiToggleTime) < KAMUI_DEBOUNCE_SEC) return;
    gLastKamuiToggleTime = now;
    SetKamuiActive(!gKamuiActive);
}

// ----------------------------------------------------------------------------
// Efek Jutsu Pendukung (SHN, SNR, KTN) dengan Null-Check Aman
// ----------------------------------------------------------------------------
static void SpawnExplosionSafe(void* creator, int type, const CVector& pos, float shake) {
    if (gFnAddExplosion9) {
        gFnAddExplosion9(nullptr, creator, type, pos, 0, true, shake, true, false);
    } else if (gFnAddExplosion8) {
        gFnAddExplosion8(nullptr, creator, type, pos, 0, true, shake, true);
    }
}

static void TriggerShunshin(void) {
    void* player = GetPlayerPedSafe();
    if (!player) return;
    CVector pos;
    if (!GetEntityPosSafe(player, &pos)) return;
    float heading = gFnFindPlayerHeading ? gFnFindPlayerHeading(-1) : 0.0f;
    // GTA SA heading: 0 = utara (+Y), berputar CCW
    pos.x += -sinf(heading) * SHUNSHIN_DISTANCE;
    pos.y +=  cosf(heading) * SHUNSHIN_DISTANCE;
    if (gFnFindGroundZ) {
        bool found = false;
        void* ent = nullptr;
        float gz = gFnFindGroundZ(pos.x, pos.y, pos.z + 25.0f, &found, &ent);
        if (found && isfinite(gz) && gz > -200.0f) {
            pos.z = gz + KAMUI_PELVIS_HEIGHT;
        }
    }
    if (SetEntityPosSafe(player, pos)) {
        gLastSafeZ = pos.z;
        gHasSafeZ = true;
        LOGI("Shunshin dieksekusi ke (%.1f, %.1f, %.1f)", pos.x, pos.y, pos.z);
    }
}

static void TriggerShinraTensei(void) {
    void* player = GetPlayerPedSafe();
    if (!player) return;
    if (!gFnAddExplosion8 && !gFnAddExplosion9) {
        LOGW("Shinra Tensei: simbol AddExplosion tidak ditemukan pada libGTASA.so");
        return;
    }
    CVector pos;
    if (!GetEntityPosSafe(player, &pos)) return;
    // Gelombang radial 6 arah mengelilingi CJ (aman bila Kamui ON karena CJ kebal sendiri)
    for (int i = 0; i < 6; ++i) {
        float ang = (float)i * (6.2831853f / 6.0f);
        CVector ePos = {
            pos.x + cosf(ang) * SHINRA_RADIUS,
            pos.y + sinf(ang) * SHINRA_RADIUS,
            pos.z
        };
        SpawnExplosionSafe(player, 1, ePos, 0.8f); // type 1 = grenade/radial shock
    }
    LOGI("Shinra Tensei dieksekusi");
}

static void TriggerKaton(void) {
    void* player = GetPlayerPedSafe();
    if (!player) return;
    if (!gFnAddExplosion8 && !gFnAddExplosion9) {
        LOGW("Katon: simbol AddExplosion tidak ditemukan pada libGTASA.so");
        return;
    }
    CVector pos;
    if (!GetEntityPosSafe(player, &pos)) return;
    float heading = gFnFindPlayerHeading ? gFnFindPlayerHeading(-1) : 0.0f;
    float fx = -sinf(heading);
    float fy =  cosf(heading);
    for (int i = 1; i <= KATON_CHAIN_COUNT; ++i) {
        CVector ePos = {
            pos.x + fx * (KATON_STEP_DIST * (float)i),
            pos.y + fy * (KATON_STEP_DIST * (float)i),
            pos.z
        };
        SpawnExplosionSafe(player, 10, ePos, 0.6f); // type 10 = fire/molotov chain
    }
    LOGI("Katon dieksekusi");
}

static void EksekusiJutsu(int idx) {
    switch (idx) {
        case JUTSU_SHN: TriggerShunshin(); break;
        case JUTSU_SNR: TriggerShinraTensei(); break;
        case JUTSU_KTN: TriggerKaton(); break;
        case JUTSU_KMU: ToggleKamui(); break;
        default: break;
    }
}

// ----------------------------------------------------------------------------
// Helper Pemrosesan Kolisi Umum (Dipakai CPed, CPhysical, & Subclass Kendaraan)
// ----------------------------------------------------------------------------
static bool ShouldSkipCollisionPhase(void) {
    return gKamuiActive || (gTransitionGrace > 0);
}

static int32_t HandleProcessEntityCollision(FnProcessEntityCollision origFn, void* self, void* other, CColPoint* colPoints) {
    if (!origFn) return 0;

    if (ShouldSkipCollisionPhase()) {
        void* player = GetPlayerPedSafe();
        void* playerVeh = gFnFindPlayerVehicle ? gFnFindPlayerVehicle(-1, false) : nullptr;

        // Phasing penuh aktif saat CJ berjalan kaki (menghindari mobil terjun bebas di luar map)
        if (player && !playerVeh) {
            if (self == player) {
                // Tembus penuh Peds & Kendaraan (tanpa dorongan/push-back)
                if (IsDynamicEntity(other)) {
                    return 0;
                }
                // Bangunan, pagar, pintu, pohon: sisakan lantai saja, buang dinding & atas pagar
                int32_t count = origFn(self, other, colPoints);
                return FilterWallColPoints(player, colPoints, count);
            }
            if (other == player && IsDynamicEntity(self)) {
                // NPC atau mobil yang menabrak CJ langsung menembus CJ
                return 0;
            }
        }
    }

    return origFn(self, other, colPoints);
}

// ----------------------------------------------------------------------------
// Hook Functions
// ----------------------------------------------------------------------------
static int32_t Hook_PedProcessEntityCollision(void* self, void* other, CColPoint* colPoints) {
    return HandleProcessEntityCollision(gOrigPedProcessCol, self, other, colPoints);
}

static int32_t Hook_PhysProcessEntityCollision(void* self, void* other, CColPoint* colPoints) {
    return HandleProcessEntityCollision(gOrigPhysProcessCol, self, other, colPoints);
}

static int32_t Hook_AutoProcessEntityCollision(void* self, void* other, CColPoint* colPoints) {
    return HandleProcessEntityCollision(gOrigAutoProcessCol, self, other, colPoints);
}

static int32_t Hook_BikeProcessEntityCollision(void* self, void* other, CColPoint* colPoints) {
    return HandleProcessEntityCollision(gOrigBikeProcessCol, self, other, colPoints);
}

static int32_t Hook_MonsterProcessEntityCollision(void* self, void* other, CColPoint* colPoints) {
    return HandleProcessEntityCollision(gOrigMonsterProcessCol, self, other, colPoints);
}

static int32_t Hook_TrailerProcessEntityCollision(void* self, void* other, CColPoint* colPoints) {
    return HandleProcessEntityCollision(gOrigTrailerProcessCol, self, other, colPoints);
}

static void Hook_PhysApplyMoveForce(void* self, CVector force) {
    if (gKamuiActive) {
        void* player = GetPlayerPedSafe();
        void* playerVeh = gFnFindPlayerVehicle ? gFnFindPlayerVehicle(-1, false) : nullptr;
        // Blokir dorongan ledakan, tabrakan mobil, dan knockback pukulan ke CJ
        if (player && !playerVeh && self == player) {
            return;
        }
    }
    if (gOrigPhysApplyMoveForce) {
        gOrigPhysApplyMoveForce(self, force);
    }
}

static bool Hook_FireInstantHit(void* selfWeapon, void* owner, CVector* start, CVector* end,
                                void* targetEntity, CVector* origin, CVector* targetPos, bool arg7, bool arg8) {
    if (!gOrigFireInstantHit) return false;
    void* player = GetPlayerPedSafe();
    bool isPlayerShot = (player != nullptr && owner == player);
    if (isPlayerShot) {
        ++gPlayerFiringDepth;
    }
    bool res = gOrigFireInstantHit(selfWeapon, owner, start, end, targetEntity, origin, targetPos, arg7, arg8);
    if (isPlayerShot && gPlayerFiringDepth > 0) {
        --gPlayerFiringDepth;
    }
    return res;
}

static bool Hook_ProcessLineOfSight(const CVector* start, const CVector* end, CColPoint* outCol, void** outEntity,
                                    bool checkBuildings, bool checkVehicles, bool checkPeds, bool checkObjects,
                                    bool checkDummies, bool seeThrough, bool ignoreSomeObjects, bool shootThrough) {
    if (!gOrigProcessLineOfSight) return false;
    bool hit = gOrigProcessLineOfSight(start, end, outCol, outEntity,
                                       checkBuildings, checkVehicles, checkPeds, checkObjects,
                                       checkDummies, seeThrough, ignoreSomeObjects, shootThrough);
    if (!hit || !gKamuiActive || gPlayerFiringDepth > 0 || !checkPeds || !outEntity || !start || !end) {
        return hit;
    }

    // Jangan pernah memfilter ray vertikal agar deteksi tanah & pijakan tetap 100% normal
    if (fabsf(end->x - start->x) < 0.05f && fabsf(end->y - start->y) < 0.05f) {
        return hit;
    }

    void* player = GetPlayerPedSafe();
    if (player && *outEntity == player) {
        *outEntity = nullptr;
        return false; // Peluru & LOS serangan musuh menembus CJ
    }
    return hit;
}

static void Hook_GenerateDamageEvent(void* victim, void* creator, int weaponType, int damageFactor, int pedPiece, int direction) {
    // Kamui satu arah: hanya abaikan damage jika korbannya adalah CJ
    if (gKamuiActive && victim && victim == GetPlayerPedSafe()) {
        return;
    }
    if (gOrigGenerateDamageEvent) {
        gOrigGenerateDamageEvent(victim, creator, weaponType, damageFactor, pedPiece, direction);
    }
}

static void Hook_ComputeDamageResponse(void* selfCalc, void* ped, void* damageResponse, bool speak) {
    // Kamui satu arah: serangan CJ ke peds tetap berjalan 100%, serangan ke CJ dibatalkan
    if (gKamuiActive && ped && ped == GetPlayerPedSafe()) {
        return;
    }
    if (gOrigComputeDamageResp) {
        gOrigComputeDamageResp(selfCalc, ped, damageResponse, speak);
    }
}

// ----------------------------------------------------------------------------
// JNI UI Overlay (WindowManager FLAG_SPLIT_TOUCH + Fallback FrameLayout)
// ----------------------------------------------------------------------------
static bool ClearJniEx(JNIEnv* env, const char* tag) {
    if (env->ExceptionCheck()) {
        LOGW("JNI exception di %s (dibersihkan)", tag);
        env->ExceptionClear();
        return true;
    }
    return false;
}

static JNIEnv* GetSafeJNIEnv(void) {
    if (!gFnNVEventGetJNIEnv) return nullptr;
    return gFnNVEventGetJNIEnv();
}

static jobject FindCurrentActivity(JNIEnv* env) {
    jclass atClass = env->FindClass("android/app/ActivityThread");
    if (!atClass || ClearJniEx(env, "FindClass ActivityThread")) return nullptr;

    jmethodID curAt = env->GetStaticMethodID(atClass, "currentActivityThread", "()Landroid/app/ActivityThread;");
    if (!curAt || ClearJniEx(env, "GetStaticMethodID currentActivityThread")) {
        env->DeleteLocalRef(atClass);
        return nullptr;
    }
    jobject atObj = env->CallStaticObjectMethod(atClass, curAt);
    if (!atObj || ClearJniEx(env, "Call currentActivityThread")) {
        env->DeleteLocalRef(atClass);
        return nullptr;
    }

    jfieldID mActField = env->GetFieldID(atClass, "mActivities", "Landroid/util/ArrayMap;");
    if (!mActField || ClearJniEx(env, "GetFieldID mActivities")) {
        env->DeleteLocalRef(atObj);
        env->DeleteLocalRef(atClass);
        return nullptr;
    }
    jobject mapObj = env->GetObjectField(atObj, mActField);
    env->DeleteLocalRef(atObj);
    env->DeleteLocalRef(atClass);
    if (!mapObj || ClearJniEx(env, "GetObjectField mActivities")) return nullptr;

    jclass mapCls = env->GetObjectClass(mapObj);
    jmethodID valuesMid = env->GetMethodID(mapCls, "values", "()Ljava/util/Collection;");
    jobject colObj = env->CallObjectMethod(mapObj, valuesMid);
    env->DeleteLocalRef(mapCls);
    env->DeleteLocalRef(mapObj);
    if (!colObj || ClearJniEx(env, "values()")) return nullptr;

    jclass colCls = env->GetObjectClass(colObj);
    jmethodID toArrMid = env->GetMethodID(colCls, "toArray", "()[Ljava/lang/Object;");
    jobjectArray arr = (jobjectArray)env->CallObjectMethod(colObj, toArrMid);
    env->DeleteLocalRef(colCls);
    env->DeleteLocalRef(colObj);
    if (!arr || ClearJniEx(env, "toArray()")) return nullptr;

    jsize len = env->GetArrayLength(arr);
    jobject foundAct = nullptr;
    for (jsize i = 0; i < len; ++i) {
        jobject rec = env->GetObjectArrayElement(arr, i);
        if (!rec) continue;
        jclass recCls = env->GetObjectClass(rec);
        jfieldID pausedF = env->GetFieldID(recCls, "paused", "Z");
        jfieldID actF = env->GetFieldID(recCls, "activity", "Landroid/app/Activity;");
        if (pausedF && actF && !ClearJniEx(env, "ActivityRecord fields")) {
            jboolean paused = env->GetBooleanField(rec, pausedF);
            if (!paused) {
                foundAct = env->GetObjectField(rec, actF);
                env->DeleteLocalRef(recCls);
                env->DeleteLocalRef(rec);
                break;
            }
        }
        env->DeleteLocalRef(recCls);
        env->DeleteLocalRef(rec);
    }
    env->DeleteLocalRef(arr);
    return foundAct;
}

static void CreateHudOverlayIfNeeded(void) {
    if (gUICreated) return;
    JNIEnv* env = GetSafeJNIEnv();
    if (!env) return;

    jobject act = FindCurrentActivity(env);
    if (!act) return;

    gActivityGlobal = env->NewGlobalRef(act);

    jclass actCls = env->GetObjectClass(act);
    jmethodID getWmMid = env->GetMethodID(actCls, "getWindowManager", "()Landroid/view/WindowManager;");
    jmethodID getWinMid = env->GetMethodID(actCls, "getWindow", "()Landroid/view/Window;");
    jobject wm = getWmMid ? env->CallObjectMethod(act, getWmMid) : nullptr;
    jobject win = getWinMid ? env->CallObjectMethod(act, getWinMid) : nullptr;
    ClearJniEx(env, "getWindow/WindowManager");

    jobject token = nullptr;
    if (win) {
        jclass winCls = env->GetObjectClass(win);
        jmethodID getDecorMid = env->GetMethodID(winCls, "getDecorView", "()Landroid/view/View;");
        jobject decor = getDecorMid ? env->CallObjectMethod(win, getDecorMid) : nullptr;
        if (decor && !ClearJniEx(env, "getDecorView")) {
            jclass viewCls = env->GetObjectClass(decor);
            jmethodID getTokMid = env->GetMethodID(viewCls, "getWindowToken", "()Landroid/os/IBinder;");
            token = getTokMid ? env->CallObjectMethod(decor, getTokMid) : nullptr;
            ClearJniEx(env, "getWindowToken");
            env->DeleteLocalRef(viewCls);
            env->DeleteLocalRef(decor);
        }
        env->DeleteLocalRef(winCls);
        env->DeleteLocalRef(win);
    }

    jclass tvCls = env->FindClass("android/widget/TextView");
    jmethodID tvCtor = tvCls ? env->GetMethodID(tvCls, "<init>", "(Landroid/content/Context;)V") : nullptr;
    jmethodID setTextMid = tvCls ? env->GetMethodID(tvCls, "setText", "(Ljava/lang/CharSequence;)V") : nullptr;
    jmethodID setTextColorMid = tvCls ? env->GetMethodID(tvCls, "setTextColor", "(I)V") : nullptr;
    jmethodID setTextSizeMid = tvCls ? env->GetMethodID(tvCls, "setTextSize", "(F)V") : nullptr;
    jmethodID setGravityMid = tvCls ? env->GetMethodID(tvCls, "setGravity", "(I)V") : nullptr;
    jmethodID setBgColorMid = tvCls ? env->GetMethodID(tvCls, "setBackgroundColor", "(I)V") : nullptr;

    jclass wmLpCls = env->FindClass("android/view/WindowManager$LayoutParams");
    jmethodID wmLpCtor = wmLpCls ? env->GetMethodID(wmLpCls, "<init>", "(IIIII)V") : nullptr;
    jfieldID lpTokF = wmLpCls ? env->GetFieldID(wmLpCls, "token", "Landroid/os/IBinder;") : nullptr;
    jfieldID lpGravF = wmLpCls ? env->GetFieldID(wmLpCls, "gravity", "I") : nullptr;
    jfieldID lpXF = wmLpCls ? env->GetFieldID(wmLpCls, "x", "I") : nullptr;
    jfieldID lpYF = wmLpCls ? env->GetFieldID(wmLpCls, "y", "I") : nullptr;

    jclass wmCls = wm ? env->GetObjectClass(wm) : nullptr;
    jmethodID wmAddMid = wmCls ? env->GetMethodID(wmCls, "addView", "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V") : nullptr;

    bool wmOk = (wm && token && wmAddMid && wmLpCls && wmLpCtor && tvCls && tvCtor);
    if (wmOk) {
        gWindowManagerGlobal = env->NewGlobalRef(wm);
        int flags = WM_FLAG_NOT_FOCUSABLE | WM_FLAG_NOT_TOUCH_MODAL | WM_FLAG_LAYOUT_IN_SCREEN | WM_FLAG_SPLIT_TOUCH;
        for (int i = 0; i < JUMLAH_JUTSU; ++i) {
            jobject tv = env->NewObject(tvCls, tvCtor, act);
            jstring lbl = env->NewStringUTF(kJutsuLabel[i]);
            env->CallVoidMethod(tv, setTextMid, lbl);
            env->DeleteLocalRef(lbl);
            env->CallVoidMethod(tv, setTextColorMid, COLOR_TEXT_WHITE);
            env->CallVoidMethod(tv, setTextSizeMid, 13.0f);
            env->CallVoidMethod(tv, setGravityMid, GRAVITY_CENTER);
            env->CallVoidMethod(tv, setBgColorMid, COLOR_BTN_OFF);

            jobject lp = env->NewObject(wmLpCls, wmLpCtor, gBtnW[i], gBtnH[i], WM_TYPE_APPLICATION_PANEL, flags, PIXEL_FORMAT_TRANSLUCENT);
            env->SetObjectField(lp, lpTokF, token);
            env->SetIntField(lp, lpGravF, GRAVITY_TOP_LEFT);
            env->SetIntField(lp, lpXF, gBtnX[i]);
            env->SetIntField(lp, lpYF, gBtnY[i]);

            env->CallVoidMethod(wm, wmAddMid, tv, lp);
            if (ClearJniEx(env, "WindowManager.addView")) {
                wmOk = false;
                env->DeleteLocalRef(lp);
                env->DeleteLocalRef(tv);
                break;
            }
            gBtnView[i] = env->NewGlobalRef(tv);
            gBtnParams[i] = env->NewGlobalRef(lp);
            env->DeleteLocalRef(lp);
            env->DeleteLocalRef(tv);
        }
    }

    if (wmOk) {
        gUsingWindowManager = true;
        gUICreated = true;
        LOGI("HUD tombol dibuat via WindowManager (FLAG_SPLIT_TOUCH)");
    } else {
        // Fallback aman: FrameLayout$LayoutParams via Activity.addContentView
        jclass flLpCls = env->FindClass("android/widget/FrameLayout$LayoutParams");
        jmethodID flLpCtor = flLpCls ? env->GetMethodID(flLpCls, "<init>", "(II)V") : nullptr;
        jfieldID gravF = flLpCls ? env->GetFieldID(flLpCls, "gravity", "I") : nullptr;
        jfieldID leftMF = flLpCls ? env->GetFieldID(flLpCls, "leftMargin", "I") : nullptr;
        jfieldID topMF = flLpCls ? env->GetFieldID(flLpCls, "topMargin", "I") : nullptr;
        jmethodID addContentMid = env->GetMethodID(actCls, "addContentView", "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V");

        if (flLpCls && flLpCtor && addContentMid && tvCls && tvCtor) {
            bool allOk = true;
            for (int i = 0; i < JUMLAH_JUTSU; ++i) {
                jobject tv = env->NewObject(tvCls, tvCtor, act);
                jstring lbl = env->NewStringUTF(kJutsuLabel[i]);
                env->CallVoidMethod(tv, setTextMid, lbl);
                env->DeleteLocalRef(lbl);
                env->CallVoidMethod(tv, setTextColorMid, COLOR_TEXT_WHITE);
                env->CallVoidMethod(tv, setTextSizeMid, 13.0f);
                env->CallVoidMethod(tv, setGravityMid, GRAVITY_CENTER);
                env->CallVoidMethod(tv, setBgColorMid, COLOR_BTN_OFF);

                jobject lp = env->NewObject(flLpCls, flLpCtor, gBtnW[i], gBtnH[i]);
                env->SetIntField(lp, gravF, GRAVITY_TOP_LEFT);
                env->SetIntField(lp, leftMF, gBtnX[i]);
                env->SetIntField(lp, topMF, gBtnY[i]);

                env->CallVoidMethod(act, addContentMid, tv, lp);
                if (ClearJniEx(env, "addContentView")) {
                    allOk = false;
                    env->DeleteLocalRef(lp);
                    env->DeleteLocalRef(tv);
                    break;
                }
                gBtnView[i] = env->NewGlobalRef(tv);
                gBtnParams[i] = env->NewGlobalRef(lp);
                env->DeleteLocalRef(lp);
                env->DeleteLocalRef(tv);
            }
            if (allOk) {
                gUsingWindowManager = false;
                gUICreated = true;
                LOGI("HUD tombol dibuat via fallback FrameLayout");
            }
        }
        if (flLpCls) env->DeleteLocalRef(flLpCls);
    }

    if (wmCls) env->DeleteLocalRef(wmCls);
    if (wmLpCls) env->DeleteLocalRef(wmLpCls);
    if (tvCls) env->DeleteLocalRef(tvCls);
    if (token) env->DeleteLocalRef(token);
    if (wm) env->DeleteLocalRef(wm);
    env->DeleteLocalRef(actCls);
    env->DeleteLocalRef(act);
}

static void pollTombolDiUI(void) {
    if (!gUICreated) {
        CreateHudOverlayIfNeeded();
        return;
    }

    int curKamui = gKamuiActive ? 1 : 0;
    if (!gPendingUISync && curKamui == gLastSyncedKamui && gModeGeser == gLastSyncedDrag) {
        return;
    }

    JNIEnv* env = GetSafeJNIEnv();
    if (!env) return;

    jclass tvCls = env->FindClass("android/widget/TextView");
    jmethodID setBgMid = tvCls ? env->GetMethodID(tvCls, "setBackgroundColor", "(I)V") : nullptr;
    jmethodID setLayoutMid = tvCls ? env->GetMethodID(tvCls, "setLayoutParams", "(Landroid/view/ViewGroup$LayoutParams;)V") : nullptr;
    jmethodID getLocMid = tvCls ? env->GetMethodID(tvCls, "getLocationOnScreen", "([I)V") : nullptr;

    jclass wmLpCls = gUsingWindowManager ? env->FindClass("android/view/WindowManager$LayoutParams") : nullptr;
    jclass flLpCls = (!gUsingWindowManager) ? env->FindClass("android/widget/FrameLayout$LayoutParams") : nullptr;
    jfieldID xF = wmLpCls ? env->GetFieldID(wmLpCls, "x", "I") : (flLpCls ? env->GetFieldID(flLpCls, "leftMargin", "I") : nullptr);
    jfieldID yF = wmLpCls ? env->GetFieldID(wmLpCls, "y", "I") : (flLpCls ? env->GetFieldID(flLpCls, "topMargin", "I") : nullptr);

    jclass wmCls = (gUsingWindowManager && gWindowManagerGlobal) ? env->GetObjectClass(gWindowManagerGlobal) : nullptr;
    jmethodID updateMid = wmCls ? env->GetMethodID(wmCls, "updateViewLayout", "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V") : nullptr;

    jintArray locArr = env->NewIntArray(2);
    for (int i = 0; i < JUMLAH_JUTSU; ++i) {
        if (!gBtnView[i] || !gBtnParams[i]) continue;
        int color = COLOR_BTN_OFF;
        if (gModeGeser) {
            color = COLOR_BTN_DRAG;
        } else if (i == JUTSU_KMU && gKamuiActive) {
            color = COLOR_BTN_KAMUI_ON;
        }
        if (setBgMid) {
            env->CallVoidMethod(gBtnView[i], setBgMid, color);
            ClearJniEx(env, "setBackgroundColor");
        }
        if (xF && yF) {
            env->SetIntField(gBtnParams[i], xF, gBtnX[i]);
            env->SetIntField(gBtnParams[i], yF, gBtnY[i]);
            if (gUsingWindowManager && updateMid) {
                env->CallVoidMethod(gWindowManagerGlobal, updateMid, gBtnView[i], gBtnParams[i]);
                ClearJniEx(env, "updateViewLayout");
            } else if (setLayoutMid) {
                env->CallVoidMethod(gBtnView[i], setLayoutMid, gBtnParams[i]);
                ClearJniEx(env, "setLayoutParams");
            }
        }
        if (gPendingConfigSave && getLocMid && locArr) {
            env->CallVoidMethod(gBtnView[i], getLocMid, locArr);
            if (!ClearJniEx(env, "getLocationOnScreen")) {
                jint pos[2] = { gBtnX[i], gBtnY[i] };
                env->GetIntArrayRegion(locArr, 0, 2, pos);
                if (pos[0] >= 0 && pos[1] >= 0) {
                    gBtnX[i] = pos[0];
                    gBtnY[i] = pos[1];
                }
            }
        }
    }

    if (locArr) env->DeleteLocalRef(locArr);
    if (wmCls) env->DeleteLocalRef(wmCls);
    if (wmLpCls) env->DeleteLocalRef(wmLpCls);
    if (flLpCls) env->DeleteLocalRef(flLpCls);
    if (tvCls) env->DeleteLocalRef(tvCls);

    if (gPendingConfigSave) {
        SaveConfig();
        gPendingConfigSave = false;
    }
    gPendingUISync = false;
    gLastSyncedKamui = curKamui;
    gLastSyncedDrag = gModeGeser;
}

// ----------------------------------------------------------------------------
// Game Loop Hook (Main Thread Aman)
// ----------------------------------------------------------------------------
static void UpdatePerFrameState(void) {
    pollTombolDiUI();

    void* player = GetPlayerPedSafe();
    void* playerVeh = gFnFindPlayerVehicle ? gFnFindPlayerVehicle(-1, false) : nullptr;
    if (gKamuiActive && player && !playerVeh) {
        UpdateKamuiGroundAnchor(player);
    }
    if (gTransitionGrace > 0) {
        --gTransitionGrace;
    }
}

static void Hook_PlayerProcessControl(void* self) {
    if (gOrigPlayerProcControl) {
        gOrigPlayerProcControl(self);
    }
    if (self && self == GetPlayerPedSafe()) {
        UpdatePerFrameState();
    }
}

static void Hook_GameProcess(void) {
    if (gOrigGameProcess) {
        gOrigGameProcess();
    }
    UpdatePerFrameState();
}

// ----------------------------------------------------------------------------
// Multi-Touch Hook (Mendukung 3+ Jari Independen dari Analog & Sprint)
// GTA SA Android AND_TouchEvent: type 1 = UP, 2 = DOWN, 3 = MOVE
// ----------------------------------------------------------------------------
static int HitTestJutsuButton(int x, int y) {
    for (int i = 0; i < JUMLAH_JUTSU; ++i) {
        if (x >= gBtnX[i] && x <= (gBtnX[i] + gBtnW[i]) &&
            y >= gBtnY[i] && y <= (gBtnY[i] + gBtnH[i])) {
            return i;
        }
    }
    return -1;
}

static void Hook_AndTouchEvent(int type, int pointerId, int posX, int posY) {
    if (pointerId >= 0 && pointerId < MAX_TOUCH_POINTERS) {
        if (type == 2) { // DOWN
            int hit = HitTestJutsuButton(posX, posY);
            if (hit >= 0) {
                gPointerOwner[pointerId] = hit;
                if (!gModeGeser) {
                    EksekusiJutsu(hit);
                } else {
                    gBtnX[hit] = posX - (gBtnW[hit] / 2);
                    gBtnY[hit] = posY - (gBtnH[hit] / 2);
                    gPendingUISync = true;
                }
                return; // hanya pointer tombol yang ditahan; jari lain tetap masuk ke game
            }
        } else if (type == 3) { // MOVE
            int owner = gPointerOwner[pointerId];
            if (owner >= 0) {
                if (gModeGeser) {
                    int nx = posX - (gBtnW[owner] / 2);
                    int ny = posY - (gBtnH[owner] / 2);
                    gBtnX[owner] = (nx < 0) ? 0 : nx;
                    gBtnY[owner] = (ny < 0) ? 0 : ny;
                    gPendingUISync = true;
                }
                return;
            }
        } else if (type == 1) { // UP
            int owner = gPointerOwner[pointerId];
            if (owner >= 0) {
                gPointerOwner[pointerId] = -1;
                if (gModeGeser) {
                    gPendingConfigSave = true;
                    gPendingUISync = true;
                }
                return;
            }
        }
    }

    if (gOrigAndTouchEvent) {
        gOrigAndTouchEvent(type, pointerId, posX, posY);
    }
}

// ----------------------------------------------------------------------------
// Entry Point AML Plugin
// ----------------------------------------------------------------------------
extern "C" void OnModLoad() {
    LOGI("=== Jutsu Pack v0.4 (Higokumaruu) dimuat ===");

    for (int i = 0; i < MAX_TOUCH_POINTERS; ++i) {
        gPointerOwner[i] = -1;
    }

    LoadConfig();

    gLibGTASA = aml->GetLibHandle("libGTASA.so");
    if (!gLibGTASA) {
        LOGE("libGTASA.so tidak ditemukan!");
        return;
    }

    // Resolusi fungsi utilitas inti
    gFnFindPlayerPed     = reinterpret_cast<FnFindPlayerPed>(ResolveSym("_Z13FindPlayerPedi"));
    gFnFindPlayerVehicle = reinterpret_cast<FnFindPlayerVehicle>(ResolveSym("_Z17FindPlayerVehicleib"));
    gFnFindPlayerCoors   = reinterpret_cast<FnFindPlayerCoors>(ResolveSym("_Z15FindPlayerCoorsi"));
    gFnFindPlayerHeading = reinterpret_cast<FnFindPlayerHeading>(ResolveSym("_Z17FindPlayerHeadingi"));
    gFnFindGroundZ       = reinterpret_cast<FnFindGroundZFor3DCoord>(ResolveSym("_ZN6CWorld21FindGroundZFor3DCoordEfffPbPP7CEntity"));
    gFnAddExplosion9     = reinterpret_cast<FnAddExplosion9>(ResolveSym("_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionType7CVectorjhfbb"));
    gFnAddExplosion8     = reinterpret_cast<FnAddExplosion8>(ResolveSym("_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionType7CVectorjhfb"));
    gFnNVEventGetJNIEnv  = reinterpret_cast<FnNVEventGetJNIEnv>(ResolveSym("_Z16NVEventGetJNIEnvv"));

    if (!gFnFindGroundZ) {
        LOGW("PERINGATAN: FindGroundZFor3DCoord tidak ditemukan, jangkar anti-tenggelam nonaktif!");
    }

    // Whitelist vtable entitas dinamis
    InitDynamicVtableWhitelist();

    // Hook Kolisi (simbol terverifikasi + subclass kendaraan opsional)
    SafeHookSym("_ZN4CPed22ProcessEntityCollisionEP7CEntityP9CColPoint",
                reinterpret_cast<void*>(Hook_PedProcessEntityCollision),
                reinterpret_cast<void**>(&gOrigPedProcessCol));
    SafeHookSym("_ZN9CPhysical22ProcessEntityCollisionEP7CEntityP9CColPoint",
                reinterpret_cast<void*>(Hook_PhysProcessEntityCollision),
                reinterpret_cast<void**>(&gOrigPhysProcessCol));
    SafeHookSym("_ZN11CAutomobile22ProcessEntityCollisionEP7CEntityP9CColPoint",
                reinterpret_cast<void*>(Hook_AutoProcessEntityCollision),
                reinterpret_cast<void**>(&gOrigAutoProcessCol));
    SafeHookSym("_ZN5CBike22ProcessEntityCollisionEP7CEntityP9CColPoint",
                reinterpret_cast<void*>(Hook_BikeProcessEntityCollision),
                reinterpret_cast<void**>(&gOrigBikeProcessCol));
    SafeHookSym("_ZN13CMonsterTruck22ProcessEntityCollisionEP7CEntityP9CColPoint",
                reinterpret_cast<void*>(Hook_MonsterProcessEntityCollision),
                reinterpret_cast<void**>(&gOrigMonsterProcessCol));
    SafeHookSym("_ZN8CTrailer22ProcessEntityCollisionEP7CEntityP9CColPoint",
                reinterpret_cast<void*>(Hook_TrailerProcessEntityCollision),
                reinterpret_cast<void**>(&gOrigTrailerProcessCol));

    // Hook dorongan fisik (cegah knockback / terlempar ledakan)
    SafeHookSym("_ZN9CPhysical14ApplyMoveForceE7CVector",
                reinterpret_cast<void*>(Hook_PhysApplyMoveForce),
                reinterpret_cast<void**>(&gOrigPhysApplyMoveForce));

    // Hook Raycast & Damage Satu Arah (CJ tetap bisa menyerang Peds)
    SafeHookSym("_ZN7CWeapon14FireInstantHitEP7CEntityP7CVectorS3_S1_S3_S3_bb",
                reinterpret_cast<void*>(Hook_FireInstantHit),
                reinterpret_cast<void**>(&gOrigFireInstantHit));
    SafeHookSym("_ZN6CWorld18ProcessLineOfSightERK7CVectorS2_R9CColPointRP7CEntitybbbbbbbb",
                reinterpret_cast<void*>(Hook_ProcessLineOfSight),
                reinterpret_cast<void**>(&gOrigProcessLineOfSight));
    SafeHookSym("_ZN7CWeapon19GenerateDamageEventEP4CPedP7CEntity11eWeaponTypei14ePedPieceTypesi",
                reinterpret_cast<void*>(Hook_GenerateDamageEvent),
                reinterpret_cast<void**>(&gOrigGenerateDamageEvent));
    SafeHookSym("_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb",
                reinterpret_cast<void*>(Hook_ComputeDamageResponse),
                reinterpret_cast<void**>(&gOrigComputeDamageResp));

    // Hook Game Loop untuk GroundZ anchor + sinkronisasi UI
    if (!SafeHookSym("_ZN10CPlayerPed14ProcessControlEv",
                     reinterpret_cast<void*>(Hook_PlayerProcessControl),
                     reinterpret_cast<void**>(&gOrigPlayerProcControl))) {
        SafeHookSym("_ZN5CGame7ProcessEv",
                    reinterpret_cast<void*>(Hook_GameProcess),
                    reinterpret_cast<void**>(&gOrigGameProcess));
    }

    // Hook Multi-Touch untuk tombol HUD
    if (!SafeHookSym("_Z14AND_TouchEventiiii",
                     reinterpret_cast<void*>(Hook_AndTouchEvent),
                     reinterpret_cast<void**>(&gOrigAndTouchEvent))) {
        SafeHookSym("AND_TouchEvent",
                    reinterpret_cast<void*>(Hook_AndTouchEvent),
                    reinterpret_cast<void**>(&gOrigAndTouchEvent));
    }

    LOGI("Inisialisasi Jutsu Pack v0.4 selesai (JUMLAH_JUTSU=%d, ModeGeser=%d)", JUMLAH_JUTSU, gModeGeser);
}
