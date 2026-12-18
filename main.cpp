#include <mod/amlmod.h>
#include <android/log.h>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string>

MYMOD(net.higokumaruu.jutsupack, Jutsu Pack, 0.1, Higokumaruu)
NEEDGAME(com.rockstargames.gtasa)

// --- 1. Wadah pengaturan untuk ketiga jutsu ---
struct PengaturanUmum
{
    bool aktif = true;
};

struct PengaturanShunshin
{
    bool aktif = true;
    float jarak = 12.0f;
    float cooldown = 3.0f;
};

struct PengaturanShinra
{
    bool aktif = true;
    float radius = 10.0f;
    float kekuatan = 15.0f;
    float cooldown = 6.0f;
};

struct PengaturanKaton
{
    bool aktif = true;
    int jumlahLedakan = 5;
    float jarakAntar = 3.5f;
    float cooldown = 5.0f;
};

static PengaturanUmum gUmum;
static PengaturanShunshin gShunshin;
static PengaturanShinra gShinra;
static PengaturanKaton gKaton;

static std::string rapikanTeks(const std::string& teks)
{
    std::size_t awal = teks.find_first_not_of(" \t\r\n");
    if (awal == std::string::npos) return "";
    std::size_t akhir = teks.find_last_not_of(" \t\r\n");
    return teks.substr(awal, akhir - awal + 1);
}

static void buatConfigBawaan(const std::string& pathIni)
{
    FILE* f = std::fopen(pathIni.c_str(), "w");
    if (f == nullptr) return;

    std::fprintf(f, "[Umum]\nAktif=%d\n\n", gUmum.aktif ? 1 : 0);

    std::fprintf(f, "[Shunshin]\nAktif=%d\nJarak=%.1f\nCooldown=%.1f\n\n",
        gShunshin.aktif ? 1 : 0, gShunshin.jarak, gShunshin.cooldown);

    std::fprintf(f, "[ShinraTensei]\nAktif=%d\nRadius=%.1f\nKekuatan=%.1f\nCooldown=%.1f\n\n",
        gShinra.aktif ? 1 : 0, gShinra.radius, gShinra.kekuatan, gShinra.cooldown);

    std::fprintf(f, "[Katon]\nAktif=%d\nJumlahLedakan=%d\nJarakAntar=%.1f\nCooldown=%.1f\n",
        gKaton.aktif ? 1 : 0, gKaton.jumlahLedakan, gKaton.jarakAntar, gKaton.cooldown);

    std::fclose(f);
}

static void muatConfig(const std::string& pathIni)
{
    FILE* f = std::fopen(pathIni.c_str(), "r");
    if (f == nullptr)
    {
        buatConfigBawaan(pathIni);
        return;
    }

    char barisBuffer[256];
    std::string bagianAktif = "";

    while (std::fgets(barisBuffer, sizeof(barisBuffer), f) != nullptr)
    {
        std::string baris = rapikanTeks(barisBuffer);
        if (baris.empty() || baris[0] == ';' || baris[0] == '#') continue;

        if (baris.front() == '[' && baris.back() == ']')
        {
            bagianAktif = rapikanTeks(baris.substr(1, baris.size() - 2));
            continue;
        }

        std::size_t posisiSama = baris.find('=');
        if (posisiSama == std::string::npos) continue;

        std::string kunci = rapikanTeks(baris.substr(0, posisiSama));
        std::string nilai = rapikanTeks(baris.substr(posisiSama + 1));

        if (bagianAktif == "Umum" && kunci == "Aktif")
        {
            gUmum.aktif = (std::atoi(nilai.c_str()) != 0);
        }
        else if (bagianAktif == "Shunshin")
        {
            if (kunci == "Aktif") gShunshin.aktif = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "Jarak") gShunshin.jarak = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Cooldown") gShunshin.cooldown = static_cast<float>(std::atof(nilai.c_str()));
        }
        else if (bagianAktif == "ShinraTensei")
        {
            if (kunci == "Aktif") gShinra.aktif = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "Radius") gShinra.radius = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Kekuatan") gShinra.kekuatan = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Cooldown") gShinra.cooldown = static_cast<float>(std::atof(nilai.c_str()));
        }
        else if (bagianAktif == "Katon")
        {
            if (kunci == "Aktif") gKaton.aktif = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "JumlahLedakan") gKaton.jumlahLedakan = std::atoi(nilai.c_str());
            else if (kunci == "JarakAntar") gKaton.jarakAntar = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Cooldown") gKaton.cooldown = static_cast<float>(std::atof(nilai.c_str()));
        }
    }

    std::fclose(f);
}

static void tulisLogStatus(const std::string& pathLog)
{
    FILE* f = std::fopen(pathLog.c_str(), "w");
    if (f == nullptr) return;

    std::fprintf(f, "=== STATUS JUTSU PACK v0.1 ===\n");
    std::fprintf(f, "Umum: Aktif=%d\n", gUmum.aktif ? 1 : 0);
    std::fprintf(f, "Shunshin: Aktif=%d | Jarak=%.1f | Cooldown=%.1f\n",
        gShunshin.aktif ? 1 : 0, gShunshin.jarak, gShunshin.cooldown);
    std::fprintf(f, "ShinraTensei: Aktif=%d | Radius=%.1f | Kekuatan=%.1f | Cooldown=%.1f\n",
        gShinra.aktif ? 1 : 0, gShinra.radius, gShinra.kekuatan, gShinra.cooldown);
    std::fprintf(f, "Katon: Aktif=%d | JumlahLedakan=%d | JarakAntar=%.1f | Cooldown=%.1f\n",
        gKaton.aktif ? 1 : 0, gKaton.jumlahLedakan, gKaton.jarakAntar, gKaton.cooldown);

    std::fclose(f);
}

struct InfoSimbol
{
    const char* nama;
    const char* simbol;
};

static void cekSimbolGTASA(const std::string& pathHasil)
{
    FILE* f = std::fopen(pathHasil.c_str(), "w");
    if (f == nullptr) return;

    void* handle = dlopen("libGTASA.so", RTLD_NOLOAD);
    if (handle == nullptr) handle = RTLD_DEFAULT;

    constexpr InfoSimbol daftarSimbol[] = {
        // --- Posisi & Teleport (Shunshin) ---
        { "SetPosn(CVector&)",           "_ZN10CPlaceable7SetPosnERK7CVector" },
        { "GetPosition()",               "_ZNK10CPlaceable11GetPositionEv" },
        { "CEntity::SetPosn(fff)",       "_ZN7CEntity7SetPosnEfff" },
        { "CEntity::Teleport(u8)",       "_ZN7CEntity8TeleportE7CVectorh" },
        { "CEntity::Teleport(bool)",     "_ZN7CEntity8TeleportE7CVectorb" },
        { "CPed::Teleport(u8)",          "_ZN4CPed8TeleportE7CVectorh" },
        { "CPed::Teleport(bool)",        "_ZN4CPed8TeleportE7CVectorb" },
        { "FindGroundZ(ff)",             "_ZN6CWorld19FindGroundZForCoordEff" },
        { "FindGroundZ3D",               "_ZN6CWorld21FindGroundZFor3DCoordEfffPbPP7CEntity" },

        // --- Api, Ledakan & Asap (Katon + Shunshin) ---
        { "AddExplosion(jhfh)",          "_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionType7CVectorjhfh" },
        { "AddExplosion(jbfb)",          "_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionType7CVectorjbfb" },
        { "AddExplosion(jbfh)",          "_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionType7CVectorjbfh" },
        { "StartFire(CVector)",          "_ZN12CFireManager9StartFireE7CVectorfhP7CEntityjah" },
        { "StartFire(CEntity)",          "_ZN12CFireManager9StartFireEP7CEntityS1_fhja" },
        { "gFireManager",                "gFireManager" },
        { "g_fxMan",                     "g_fxMan" },
        { "CreateFxSystem(u8)",          "_ZN11FxManager_c14CreateFxSystemEPcP5RwV3dP11RwMatrixTagh" },
        { "CreateFxSystem(bool)",        "_ZN11FxManager_c14CreateFxSystemEPcP5RwV3dP11RwMatrixTagb" },
        { "FxSystem::PlayAndKill",       "_ZN10FxSystem_c11PlayAndKillEv" },

        // --- Area & Dorongan (Shinra Tensei Mini) ---
        { "FindObjectsInRange(bool)",    "_ZN6CWorld18FindObjectsInRangeERK7CVectorfbPssPP7CEntitybbbbb" },
        { "FindObjectsInRange(u8)",      "_ZN6CWorld18FindObjectsInRangeERK7CVectorfhPssPP7CEntityhhhhh" },
        { "ApplyMoveForce(CVector)",     "_ZN9CPhysical14ApplyMoveForceE7CVector" },
        { "ApplyForce(bool)",            "_ZN9CPhysical10ApplyForceE7CVectorS0_b" },
        { "ApplyForce(u8)",              "_ZN9CPhysical10ApplyForceE7CVectorS0_h" },
        { "ApplyTurnForce",              "_ZN9CPhysical14ApplyTurnForceE7CVectorS0_" },

        // --- Teks di Layar (Notifikasi Jutsu) ---
        { "SetHelpMessage(PKcbbb)",      "_ZN4CHud14SetHelpMessageEPKcbbb" },
        { "SetHelpMessage(PKtbbb)",      "_ZN4CHud14SetHelpMessageEPKtbbb" },
        { "SetHelpMessage(PKcb)",        "_ZN4CHud14SetHelpMessageEPKcb" },
        { "AddMessageJumpQ(Ptjtb)",      "_ZN9CMessages15AddMessageJumpQEPtjtb" },
        { "AddMessageJumpQ(Pcjtb)",      "_ZN9CMessages15AddMessageJumpQEPcjtb" },
        { "AddMessageJumpQ(Ptjth)",      "_ZN9CMessages15AddMessageJumpQEPtjth" },

        // --- JNI / Activity (Tombol Overlay Opsi C) ---
        { "globalActivity",              "globalActivity" },
        { "g_pActivity",                 "g_pActivity" },
        { "vm",                          "vm" },
        { "g_vm",                        "g_vm" },
        { "JNI_OnLoad",                  "JNI_OnLoad" },
        { "NVEventGetActivity(C)",       "NVEventGetActivity" },
        { "NVEventGetActivity(C++)",     "_Z18NVEventGetActivityv" },
        { "NvUtilGetJavaVM",             "_Z15NvUtilGetJavaVMv" },
        { "OS_ThreadGetJNIEnv",          "_Z18OS_ThreadGetJNIEnvv" }
    };

    constexpr std::size_t jumlah = sizeof(daftarSimbol) / sizeof(daftarSimbol[0]);
    std::size_t ada = 0;

    std::fprintf(f, "=== CEK SIMBOL TAHAP 2 ===\n\n");
    for (std::size_t i = 0; i < jumlah; ++i)
    {
        bool ketemu = (dlsym(handle, daftarSimbol[i].simbol) != nullptr);
        if (ketemu) ++ada;
        std::fprintf(f, "%s %s\n", ketemu ? "[ADA]" : "[NO ]", daftarSimbol[i].nama);
    }

    std::fprintf(f, "\nTotal ketemu: %zu dari %zu\n", ada, jumlah);
    std::fclose(f);
}

extern "C" void OnModLoad()
{
    if (aml == nullptr) return;

    const char* rawPath = aml->GetConfigPath();
    if (rawPath == nullptr || rawPath[0] == '\0') return;

    std::string folderConfig(rawPath);
    if (folderConfig.back() != '/') folderConfig += '/';

    muatConfig(folderConfig + "JutsuPack.ini");
    tulisLogStatus(folderConfig + "JutsuPack_status.txt");
    cekSimbolGTASA(folderConfig + "JutsuPack_cek_gtasa.txt");

    __android_log_print(ANDROID_LOG_INFO, "JutsuPack", "Cek simbol tahap 2 selesai.");
}
