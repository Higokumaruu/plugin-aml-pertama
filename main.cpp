#include <mod/amlmod.h>
#include <android/log.h>
#include <cstddef>
#include <cstdint>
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

// --- 2. Membuat JutsuPack.ini bawaan jika file belum ada ---
static void buatConfigBawaan(const std::string& pathIni)
{
    FILE* f = std::fopen(pathIni.c_str(), "w");
    if (f == nullptr) return;

    std::fprintf(f, "[Umum]\n");
    std::fprintf(f, "Aktif=%d\n\n", gUmum.aktif ? 1 : 0);

    std::fprintf(f, "[Shunshin]\n");
    std::fprintf(f, "Aktif=%d\n", gShunshin.aktif ? 1 : 0);
    std::fprintf(f, "Jarak=%.1f\n", gShunshin.jarak);
    std::fprintf(f, "Cooldown=%.1f\n\n", gShunshin.cooldown);

    std::fprintf(f, "[ShinraTensei]\n");
    std::fprintf(f, "Aktif=%d\n", gShinra.aktif ? 1 : 0);
    std::fprintf(f, "Radius=%.1f\n", gShinra.radius);
    std::fprintf(f, "Kekuatan=%.1f\n", gShinra.kekuatan);
    std::fprintf(f, "Cooldown=%.1f\n\n", gShinra.cooldown);

    std::fprintf(f, "[Katon]\n");
    std::fprintf(f, "Aktif=%d\n", gKaton.aktif ? 1 : 0);
    std::fprintf(f, "JumlahLedakan=%d\n", gKaton.jumlahLedakan);
    std::fprintf(f, "JarakAntar=%.1f\n", gKaton.jarakAntar);
    std::fprintf(f, "Cooldown=%.1f\n", gKaton.cooldown);

    std::fclose(f);
}

// --- 3. Membaca isi JutsuPack.ini ke dalam variabel C++ ---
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

        if (baris.empty() || baris[0] == ';' || baris[0] == '#')
            continue;

        if (baris.front() == '[' && baris.back() == ']')
        {
            bagianAktif = rapikanTeks(baris.substr(1, baris.size() - 2));
            continue;
        }

        std::size_t posisiSama = baris.find('=');
        if (posisiSama == std::string::npos)
            continue;

        std::string kunci = rapikanTeks(baris.substr(0, posisiSama));
        std::string nilai = rapikanTeks(baris.substr(posisiSama + 1));

        if (bagianAktif == "Umum")
        {
            if (kunci == "Aktif") gUmum.aktif = (std::atoi(nilai.c_str()) != 0);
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

// --- 4. Laporan status konfigurasi ---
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

// --- 5. Cek ketersediaan simbol inti di libGTASA.so (aman, tidak memanggil fungsi) ---
struct InfoSimbol
{
    const char* nama;
    const char* simbol;
};

static void cekSimbolGTASA(const std::string& pathHasil)
{
    FILE* f = std::fopen(pathHasil.c_str(), "w");
    if (f == nullptr) return;

    dlerror();
    void* handle = dlopen("libGTASA.so", RTLD_NOLOAD);
    const char* errHandle = dlerror();
    bool pakaiDefault = false;
    if (handle == nullptr)
    {
        handle = RTLD_DEFAULT;
        pakaiDefault = true;
    }

    constexpr InfoSimbol daftarSimbol[] = {
        { "CGame::Process()",                     "_ZN5CGame7ProcessEv" },
        { "FindPlayerPed(int)",                   "_Z13FindPlayerPedi" },
        { "FindPlayerCoors(int)",                 "_Z15FindPlayerCoorsi" },
        { "FindPlayerHeading(int)",               "_Z17FindPlayerHeadingi" },
        { "FindPlayerVehicle(int, bool)",         "_Z17FindPlayerVehicleib" },
        { "CPools::ms_pPedPool",                  "_ZN6CPools11ms_pPedPoolE" },
        { "CPools::ms_pVehiclePool",              "_ZN6CPools15ms_pVehiclePoolE" },
        { "CTimer::ms_fTimeStep",                 "_ZN6CTimer12ms_fTimeStepE" },
        { "CTimer::m_snTimeInMilliseconds",       "_ZN6CTimer22m_snTimeInMillisecondsE" },
        { "CPlaceable::SetPosn(float,float,float)", "_ZN10CPlaceable7SetPosnEfff" },
        { "CTouchInterface::IsTouchDown(int)",    "_ZN15CTouchInterface11IsTouchDownEi" },
        { "OS_ScreenGetWidth()",                  "_Z17OS_ScreenGetWidthv" },
        { "OS_ScreenGetHeight()",                 "_Z18OS_ScreenGetHeightv" }
    };

    constexpr std::size_t jumlahSimbol = sizeof(daftarSimbol) / sizeof(daftarSimbol[0]);
    std::size_t jumlahAda = 0;

    std::fprintf(f, "=== CEK SIMBOL LIBGTASA.SO ===\n");
    std::fprintf(f, "Sumber: %s\n", pakaiDefault ? "RTLD_DEFAULT (fallback)" : "libGTASA.so (RTLD_NOLOAD)");
    if (pakaiDefault && errHandle != nullptr)
    {
        std::fprintf(f, "Catatan dlopen: %s\n", errHandle);
    }
    std::fprintf(f, "\n");

    for (std::size_t i = 0; i < jumlahSimbol; ++i)
    {
        void* addr = dlsym(handle, daftarSimbol[i].simbol);
        if (addr != nullptr)
        {
            ++jumlahAda;
            std::fprintf(f, "[ADA]       %s -> 0x%llx\n",
                daftarSimbol[i].nama,
                static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(addr)));
        }
        else
        {
            std::fprintf(f, "[TIDAK ADA] %s (%s)\n", daftarSimbol[i].nama, daftarSimbol[i].simbol);
        }
    }

    std::fprintf(f, "\nTotal ketemu: %zu dari %zu\n", jumlahAda, jumlahSimbol);
    std::fprintf(f, "Catatan: TIDAK ADA bisa berarti simbol disembunyikan atau beda tipe parameter.\n");
    std::fclose(f);
}

// --- 6. Titik mulai saat game dibuka ---
extern "C" void OnModLoad()
{
    if (aml == nullptr) return;

    const char* rawPath = aml->GetConfigPath();
    if (rawPath == nullptr || rawPath[0] == '\0') return;

    std::string folderConfig(rawPath);
    if (folderConfig.back() != '/')
    {
        folderConfig += '/';
    }

    std::string pathIni = folderConfig + "JutsuPack.ini";
    std::string pathLog = folderConfig + "JutsuPack_status.txt";
    std::string pathCek = folderConfig + "JutsuPack_cek_gtasa.txt";

    muatConfig(pathIni);
    tulisLogStatus(pathLog);
    cekSimbolGTASA(pathCek);

    __android_log_print(
        ANDROID_LOG_INFO,
        "JutsuPack",
        "JutsuPack v0.1 + cek simbol selesai dijalankan!"
    );
}
