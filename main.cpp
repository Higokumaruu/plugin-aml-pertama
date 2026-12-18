#include <mod/amlmod.h>
#include <android/log.h>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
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

// Disimpan di luar fungsi supaya nanti bisa dipakai semua jutsu
static PengaturanUmum gUmum;
static PengaturanShunshin gShunshin;
static PengaturanShinra gShinra;
static PengaturanKaton gKaton;

// Merapikan spasi atau karakter enter di awal/akhir teks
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

// --- 4. Menulis hasil bacaan ke file laporan untuk dites di ZArchiver ---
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

// --- 5. Titik mulai saat game dibuka ---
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

    muatConfig(pathIni);
    tulisLogStatus(pathLog);

    __android_log_print(
        ANDROID_LOG_INFO,
        "JutsuPack",
        "JutsuPack v0.1 dimuat! Umum=%d Shunshin=%d Shinra=%d Katon=%d",
        gUmum.aktif ? 1 : 0,
        gShunshin.aktif ? 1 : 0,
        gShinra.aktif ? 1 : 0,
        gKaton.aktif ? 1 : 0
    );
}
