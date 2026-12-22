#include <mod/amlmod.h>
#include <android/log.h>
#include <jni.h>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string>
#include <strings.h>
#include <time.h>
#include <cstring>
#include <type_traits>
#include <elf.h>
#include <link.h>
#include <unistd.h>



static bool gBisaShowToast       = false;
static bool gBisaGetJNIEnv       = false;
static bool gBisaDoVibro         = false;
static bool gBisaPushUI          = false;
static bool gBisaDisplaySize     = false;
static bool gBisaCurrentActivity = false;
static bool gBisaDisplayDPI      = false;
static bool gBisaForeground      = false;


MYMOD(net.higokumaruu.jutsupack, Jutsu Pack, 0.2, Higokumaruu)
NEEDGAME(com.rockstargames.gtasa)

// =======================================================
// 1. WADAH PENGATURAN (JutsuPack.ini)
// =======================================================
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

struct PengaturanTombol
{
    int ukuran = 52;
    int transparansi = 75;
    int jarakTepiKanan = 16;
    int posisiAtasPersen = 38;
    int jarakAntar = 8;
    bool susunanVertikal = true;
    bool modeGeser = false;
    int posX[3] = { -1, -1, -1 };
    int posY[3] = { -1, -1, -1 };
};

static PengaturanUmum gUmum;
static PengaturanShunshin gShunshin;
static PengaturanShinra gShinra;
static PengaturanKaton gKaton;
static PengaturanTombol gTombol;

static std::string gPathIni;
static std::string gPathLogTombol;

// =======================================================
// 2. DATA TOMBOL & STATUS RUNTIME
// =======================================================
static constexpr int JUMLAH_JUTSU = 3;
static const char* const gLabelSiap[JUMLAH_JUTSU]   = { "SHN", "SNR", "KTN" };
static const char* const gNamaJutsu[JUMLAH_JUTSU]   = { "Shunshin", "Shinra Tensei", "Katon" };
static const uint32_t gWarnaIsi[JUMLAH_JUTSU]       = { 0xD0111827u, 0xD01B1429u, 0xD0261411u };
static const uint32_t gWarnaGaris[JUMLAH_JUTSU]     = { 0xFF38BDF8u, 0xFFA78BFAu, 0xFFFB923Cu };

static std::atomic<bool> gTombolDibuat(false);
static std::atomic<bool> gTaskSedangJalan(false);
static bool gSudahLogTungguActivity = false;

static double gCooldownSampai[JUMLAH_JUTSU] = { 0.0, 0.0, 0.0 };
static int gDetikTerakhir[JUMLAH_JUTSU] = { 0, 0, 0 };
static int gJumlahKetuk[JUMLAH_JUTSU] = { 0, 0, 0 };
static double gWaktuCobaBuat = 0.0;
static double gWaktuPollTerakhir = 0.0;
static bool gGameLoopPernahJalan = false;

// Referensi & method ID JNI (hanya disentuh di UI thread)
static jobject gActivityRef = nullptr;
static jobject gContainerRef = nullptr;
static jobject gBtnRef[JUMLAH_JUTSU] = { nullptr, nullptr, nullptr };
static jmethodID gMidIsChecked = nullptr;
static jmethodID gMidSetChecked = nullptr;
static jmethodID gMidSetText = nullptr;
static jmethodID gMidSetTextOn = nullptr;
static jmethodID gMidSetTextOff = nullptr;
static jmethodID gMidSetAlpha = nullptr;
static float gAlphaSiap = 0.75f;

// Fungsi asli CGame::Process()
static void (*Orig_CGameProcess)() = nullptr;

// Penjaga otomatis agar flag gTaskSedangJalan selalu dilepas saat fungsi selesai
struct LepasTaskGuard
{
    ~LepasTaskGuard() { gTaskSedangJalan.store(false); }
};

// =======================================================
// 3. BANTUAN WAKTU, TEKS, DAN LOG
// =======================================================
static double waktuSekarangDetik()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

static int batasiInt(int nilai, int minimal, int maksimal)
{
    if (nilai < minimal) return minimal;
    if (nilai > maksimal) return maksimal;
    return nilai;
}

static float batasiFloat(float nilai, float minimal, float maksimal)
{
    if (nilai < minimal) return minimal;
    if (nilai > maksimal) return maksimal;
    return nilai;
}

static std::string rapikanTeks(const std::string& teks)
{
    std::size_t awal = teks.find_first_not_of(" \t\r\n");
    if (awal == std::string::npos) return "";
    std::size_t akhir = teks.find_last_not_of(" \t\r\n");
    return teks.substr(awal, akhir - awal + 1);
}

static void tulisLogTombol(const char* pesan, bool timpaBaru = false)
{
    if (gPathLogTombol.empty()) return;
    FILE* f = std::fopen(gPathLogTombol.c_str(), timpaBaru ? "w" : "a");
    if (f == nullptr) return;
    std::fprintf(f, "[%.2fs] %s\n", waktuSekarangDetik(), pesan);
    std::fclose(f);
}

static bool cekErrorJNI(JNIEnv* env, const char* tahap)
{
    if (env == nullptr || !env->ExceptionCheck()) return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    char buf[160];
    std::snprintf(buf, sizeof(buf), "JNI ERROR di tahap: %s", tahap);
    tulisLogTombol(buf);
    return true;
}

static void setTeksTombol(JNIEnv* env, jobject btn, const char* teks)
{
    jstring jTeks = env->NewStringUTF(teks);
    if (jTeks == nullptr) return;
    if (gMidSetTextOff != nullptr) env->CallVoidMethod(btn, gMidSetTextOff, jTeks);
    if (gMidSetTextOn != nullptr) env->CallVoidMethod(btn, gMidSetTextOn, jTeks);
    if (gMidSetText != nullptr) env->CallVoidMethod(btn, gMidSetText, jTeks);
    env->DeleteLocalRef(jTeks);
    cekErrorJNI(env, "setTeksTombol");
}

static void bersihkanRefTombol(JNIEnv* env)
{
    for (int i = 0; i < JUMLAH_JUTSU; ++i)
    {
        if (gBtnRef[i] != nullptr)
        {
            env->DeleteGlobalRef(gBtnRef[i]);
            gBtnRef[i] = nullptr;
        }
    }
    if (gContainerRef != nullptr)
    {
        env->DeleteGlobalRef(gContainerRef);
        gContainerRef = nullptr;
    }
    if (gActivityRef != nullptr)
    {
        env->DeleteGlobalRef(gActivityRef);
        gActivityRef = nullptr;
    }
}

// =======================================================
// 4. BACA / BUAT / PERBARUI JutsuPack.ini
// =======================================================
static void tulisBagianTombol(FILE* f)
{
    std::fprintf(f, "[Tombol]\n");
    std::fprintf(f, "Ukuran=%d\n", gTombol.ukuran);
    std::fprintf(f, "Transparansi=%d\n", gTombol.transparansi);
    std::fprintf(f, "JarakTepiKanan=%d\n", gTombol.jarakTepiKanan);
    std::fprintf(f, "PosisiAtasPersen=%d\n", gTombol.posisiAtasPersen);
    std::fprintf(f, "JarakAntar=%d\n", gTombol.jarakAntar);
    std::fprintf(f, "Susunan=%s\n", gTombol.susunanVertikal ? "Vertikal" : "Horizontal");
    std::fprintf(f, "ModeGeser=%d\n", gTombol.modeGeser ? 1 : 0);
    std::fprintf(f, "PosX_SHN=%d\n", gTombol.posX[0]);
    std::fprintf(f, "PosY_SHN=%d\n", gTombol.posY[0]);
    std::fprintf(f, "PosX_SNR=%d\n", gTombol.posX[1]);
    std::fprintf(f, "PosY_SNR=%d\n", gTombol.posY[1]);
    std::fprintf(f, "PosX_KTN=%d\n", gTombol.posX[2]);
    std::fprintf(f, "PosY_KTN=%d\n", gTombol.posY[2]);
}

static void buatConfigBawaan(const std::string& pathIni);

static void simpanConfigKeIni()
{
    if (gPathIni.empty()) return;
    buatConfigBawaan(gPathIni);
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

    std::fprintf(f, "[Katon]\nAktif=%d\nJumlahLedakan=%d\nJarakAntar=%.1f\nCooldown=%.1f\n\n",
        gKaton.aktif ? 1 : 0, gKaton.jumlahLedakan, gKaton.jarakAntar, gKaton.cooldown);

    tulisBagianTombol(f);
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
    bool adaBagianTombol = false;

    while (std::fgets(barisBuffer, sizeof(barisBuffer), f) != nullptr)
    {
        std::string baris = rapikanTeks(barisBuffer);
        if (baris.empty() || baris[0] == ';' || baris[0] == '#') continue;

        if (baris.front() == '[' && baris.back() == ']')
        {
            bagianAktif = rapikanTeks(baris.substr(1, baris.size() - 2));
            if (bagianAktif == "Tombol") adaBagianTombol = true;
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
            else if (kunci == "Cooldown") gShunshin.cooldown = batasiFloat(static_cast<float>(std::atof(nilai.c_str())), 0.0f, 60.0f);
        }
        else if (bagianAktif == "ShinraTensei")
        {
            if (kunci == "Aktif") gShinra.aktif = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "Radius") gShinra.radius = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Kekuatan") gShinra.kekuatan = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Cooldown") gShinra.cooldown = batasiFloat(static_cast<float>(std::atof(nilai.c_str())), 0.0f, 60.0f);
        }
        else if (bagianAktif == "Katon")
        {
            if (kunci == "Aktif") gKaton.aktif = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "JumlahLedakan") gKaton.jumlahLedakan = std::atoi(nilai.c_str());
            else if (kunci == "JarakAntar") gKaton.jarakAntar = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Cooldown") gKaton.cooldown = batasiFloat(static_cast<float>(std::atof(nilai.c_str())), 0.0f, 60.0f);
        }
        else if (bagianAktif == "Tombol")
        {
            if (kunci == "Ukuran") gTombol.ukuran = batasiInt(std::atoi(nilai.c_str()), 28, 120);
            else if (kunci == "Transparansi") gTombol.transparansi = batasiInt(std::atoi(nilai.c_str()), 20, 100);
            else if (kunci == "JarakTepiKanan") gTombol.jarakTepiKanan = batasiInt(std::atoi(nilai.c_str()), 0, 300);
            else if (kunci == "PosisiAtasPersen") gTombol.posisiAtasPersen = batasiInt(std::atoi(nilai.c_str()), 0, 85);
            else if (kunci == "JarakAntar") gTombol.jarakAntar = batasiInt(std::atoi(nilai.c_str()), 0, 40);
            else if (kunci == "Susunan") gTombol.susunanVertikal = (strcasecmp(nilai.c_str(), "Horizontal") != 0);
            else if (kunci == "ModeGeser") gTombol.modeGeser = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "PosX_SHN") gTombol.posX[0] = std::atoi(nilai.c_str());
            else if (kunci == "PosY_SHN") gTombol.posY[0] = std::atoi(nilai.c_str());
            else if (kunci == "PosX_SNR") gTombol.posX[1] = std::atoi(nilai.c_str());
            else if (kunci == "PosY_SNR") gTombol.posY[1] = std::atoi(nilai.c_str());
            else if (kunci == "PosX_KTN") gTombol.posX[2] = std::atoi(nilai.c_str());
            else if (kunci == "PosY_KTN") gTombol.posY[2] = std::atoi(nilai.c_str());
        }
    }

    std::fclose(f);

    // Tambahkan bagian [Tombol] otomatis jika file JutsuPack.ini lama belum memilikinya
    if (!adaBagianTombol)
    {
        FILE* fAppend = std::fopen(pathIni.c_str(), "a");
        if (fAppend != nullptr)
        {
            std::fprintf(fAppend, "\n");
            tulisBagianTombol(fAppend);
            std::fclose(fAppend);
        }
    }

    gAlphaSiap = static_cast<float>(gTombol.transparansi) / 100.0f;
}

static void tulisLogStatus(const std::string& pathLog)
{
    FILE* f = std::fopen(pathLog.c_str(), "w");
    if (f == nullptr) return;

    std::fprintf(f, "=== STATUS JUTSU PACK v0.2 (TEST TOMBOL) ===\n");
    std::fprintf(f, "Umum: Aktif=%d\n", gUmum.aktif ? 1 : 0);
    std::fprintf(f, "Shunshin: Aktif=%d | Jarak=%.1f | Cooldown=%.1f\n",
        gShunshin.aktif ? 1 : 0, gShunshin.jarak, gShunshin.cooldown);
    std::fprintf(f, "ShinraTensei: Aktif=%d | Radius=%.1f | Kekuatan=%.1f | Cooldown=%.1f\n",
        gShinra.aktif ? 1 : 0, gShinra.radius, gShinra.kekuatan, gShinra.cooldown);
    std::fprintf(f, "Katon: Aktif=%d | JumlahLedakan=%d | JarakAntar=%.1f | Cooldown=%.1f\n",
        gKaton.aktif ? 1 : 0, gKaton.jumlahLedakan, gKaton.jarakAntar, gKaton.cooldown);
    std::fprintf(f, "Tombol: Ukuran=%d | Transparansi=%d | TepiKanan=%d | Atas%%=%d | Antar=%d | Susunan=%s\n",
        gTombol.ukuran, gTombol.transparansi, gTombol.jarakTepiKanan,
        gTombol.posisiAtasPersen, gTombol.jarakAntar,
        gTombol.susunanVertikal ? "Vertikal" : "Horizontal");

    std::fclose(f);
}

// =======================================================
// 5. PEMBUATAN & PEMBACAAN TOMBOL OVERLAY (JAVA UI THREAD)
// =======================================================
static void setKotakTombolIdx(int idx, float x1, float y1, float x2, float y2, float padPx);

static void buatTombolDiUI(void* /*data*/)
{
    LepasTaskGuard lepas;
        if (aml == nullptr || gTombolDibuat.load() || !gBisaGetJNIEnv || !gBisaCurrentActivity) return;


    JNIEnv* env = aml->GetJNIEnvironment();
    if (env == nullptr)
    {
        tulisLogTombol("GAGAL: GetJNIEnvironment() mengembalikan NULL.");
        return;
    }

    jobject act = aml->GetCurrentActivity();
    if (act == nullptr)
    {
        if (!gSudahLogTungguActivity)
        {
            tulisLogTombol("Menunggu Activity aktif...");
            gSudahLogTungguActivity = true;
        }
        return;
    }

    // Ambil ukuran layar & DPI agar ukuran tombol proporsional di semua HP
    int wLayar = 0, hLayar = 0;
        if (gBisaDisplaySize) aml->GetDisplaySize(&wLayar, &hLayar);
    
        int dpi = gBisaDisplayDPI ? aml->GetDisplayDPI() : 0;
    
    float skala = (dpi > 0) ? (static_cast<float>(dpi) / 160.0f) : 2.5f;
    int tinggiLandscape = (wLayar > 0 && hLayar > 0) ? ((wLayar < hLayar) ? wLayar : hLayar) : 1080;

    auto dpKePx = [skala](int dp) -> int {
        int px = static_cast<int>(std::lround(dp * skala));
        return (px < 1) ? 1 : px;
    };

    int ukuranPx = dpKePx(gTombol.ukuran);
    int marginKananPx = dpKePx(gTombol.jarakTepiKanan);
    int marginAntarPx = dpKePx(gTombol.jarakAntar);
    int marginAtasPx = (tinggiLandscape * gTombol.posisiAtasPersen) / 100;
    int sudutPx = ukuranPx / 3;
    int tebalGarisPx = dpKePx(2);
    float teksSp = batasiFloat(static_cast<float>(gTombol.ukuran) * 0.25f, 10.0f, 22.0f);

    // Cari kelas-kelas Android
    jclass clsActivity = env->GetObjectClass(act);
    jclass clsLL       = env->FindClass("android/widget/LinearLayout");
    jclass clsLLP      = env->FindClass("android/widget/LinearLayout$LayoutParams");
    jclass clsFLP      = env->FindClass("android/widget/FrameLayout$LayoutParams");
    jclass clsToggle   = env->FindClass("android/widget/ToggleButton");
    jclass clsGD       = env->FindClass("android/graphics/drawable/GradientDrawable");

    if (cekErrorJNI(env, "FindClass") || !clsActivity || !clsLL || !clsLLP || !clsFLP || !clsToggle || !clsGD)
    {
        tulisLogTombol("GAGAL: Salah satu kelas Android tidak ditemukan.");
        if (clsActivity) env->DeleteLocalRef(clsActivity);
        if (clsLL) env->DeleteLocalRef(clsLL);
        if (clsLLP) env->DeleteLocalRef(clsLLP);
        if (clsFLP) env->DeleteLocalRef(clsFLP);
        if (clsToggle) env->DeleteLocalRef(clsToggle);
        if (clsGD) env->DeleteLocalRef(clsGD);
        return;
    }

    // Method ID untuk Activity & Layout
    jmethodID midAddContent  = env->GetMethodID(clsActivity, "addContentView", "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V");
    jmethodID midLLCtor      = env->GetMethodID(clsLL, "<init>", "(Landroid/content/Context;)V");
    jmethodID midLLOrient    = env->GetMethodID(clsLL, "setOrientation", "(I)V");
    jmethodID midLLGravity   = env->GetMethodID(clsLL, "setGravity", "(I)V");
    jmethodID midLLAddView   = env->GetMethodID(clsLL, "addView", "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V");
    jmethodID midLLPCtor     = env->GetMethodID(clsLLP, "<init>", "(II)V");
    jmethodID midLLPMargins  = env->GetMethodID(clsLLP, "setMargins", "(IIII)V");
    jmethodID midFLPCtor     = env->GetMethodID(clsFLP, "<init>", "(III)V");
    jmethodID midFLPMargins  = env->GetMethodID(clsFLP, "setMargins", "(IIII)V");

    // Method ID untuk GradientDrawable
    jmethodID midGDCtor      = env->GetMethodID(clsGD, "<init>", "()V");
    jmethodID midGDShape     = env->GetMethodID(clsGD, "setShape", "(I)V");
    jmethodID midGDColor     = env->GetMethodID(clsGD, "setColor", "(I)V");
    jmethodID midGDStroke    = env->GetMethodID(clsGD, "setStroke", "(II)V");
    jmethodID midGDRadius    = env->GetMethodID(clsGD, "setCornerRadius", "(F)V");

    // Method ID untuk ToggleButton
    jmethodID midBtnCtor     = env->GetMethodID(clsToggle, "<init>", "(Landroid/content/Context;)V");
    jmethodID midAllCaps     = env->GetMethodID(clsToggle, "setAllCaps", "(Z)V");
    jmethodID midTextSize    = env->GetMethodID(clsToggle, "setTextSize", "(IF)V");
    jmethodID midTextColor   = env->GetMethodID(clsToggle, "setTextColor", "(I)V");
    jmethodID midBtnGravity  = env->GetMethodID(clsToggle, "setGravity", "(I)V");
    jmethodID midPadding     = env->GetMethodID(clsToggle, "setPadding", "(IIII)V");
    jmethodID midMinW        = env->GetMethodID(clsToggle, "setMinWidth", "(I)V");
    jmethodID midMinimumW    = env->GetMethodID(clsToggle, "setMinimumWidth", "(I)V");
    jmethodID midMinH        = env->GetMethodID(clsToggle, "setMinHeight", "(I)V");
    jmethodID midMinimumH    = env->GetMethodID(clsToggle, "setMinimumHeight", "(I)V");
    jmethodID midSetBg       = env->GetMethodID(clsToggle, "setBackground", "(Landroid/graphics/drawable/Drawable;)V");
    jmethodID midFocus       = env->GetMethodID(clsToggle, "setFocusable", "(Z)V");
    jmethodID midFocusTouch  = env->GetMethodID(clsToggle, "setFocusableInTouchMode", "(Z)V");
    jmethodID midClickable   = env->GetMethodID(clsToggle, "setClickable", "(Z)V");

    gMidIsChecked  = env->GetMethodID(clsToggle, "isChecked", "()Z");
    gMidSetChecked = env->GetMethodID(clsToggle, "setChecked", "(Z)V");
    gMidSetText    = env->GetMethodID(clsToggle, "setText", "(Ljava/lang/CharSequence;)V");
    gMidSetTextOn  = env->GetMethodID(clsToggle, "setTextOn", "(Ljava/lang/CharSequence;)V");
    gMidSetTextOff = env->GetMethodID(clsToggle, "setTextOff", "(Ljava/lang/CharSequence;)V");
    gMidSetAlpha   = env->GetMethodID(clsToggle, "setAlpha", "(F)V");

    if (cekErrorJNI(env, "GetMethodID") || !midAddContent || !midLLCtor || !midFLPCtor || !midBtnCtor || !gMidIsChecked || !gMidSetChecked)
    {
        tulisLogTombol("GAGAL: Method ID JNI tidak lengkap.");
        env->DeleteLocalRef(clsActivity);
        env->DeleteLocalRef(clsLL);
        env->DeleteLocalRef(clsLLP);
        env->DeleteLocalRef(clsFLP);
        env->DeleteLocalRef(clsToggle);
        env->DeleteLocalRef(clsGD);
        return;
    }

    // Buat wadah LinearLayout (Vertikal=1 atau Horizontal=0)
    jobject ll = env->NewObject(clsLL, midLLCtor, act);
    if (!ll || cekErrorJNI(env, "new LinearLayout"))
    {
        tulisLogTombol("GAGAL membuat LinearLayout.");
        env->DeleteLocalRef(clsActivity);
        env->DeleteLocalRef(clsLL);
        env->DeleteLocalRef(clsLLP);
        env->DeleteLocalRef(clsFLP);
        env->DeleteLocalRef(clsToggle);
        env->DeleteLocalRef(clsGD);
        return;
    }
    env->CallVoidMethod(ll, midLLOrient, gTombol.susunanVertikal ? 1 : 0);
    env->CallVoidMethod(ll, midLLGravity, 17); // Gravity.CENTER

    bool aktifJutsu[JUMLAH_JUTSU] = { gShunshin.aktif, gShinra.aktif, gKaton.aktif };
    int jumlahTombolAktif = 0;

    for (int i = 0; i < JUMLAH_JUTSU; ++i)
    {
        if (!aktifJutsu[i]) continue;

        jobject btn = env->NewObject(clsToggle, midBtnCtor, act);
        if (!btn || cekErrorJNI(env, "new ToggleButton")) continue;

        env->CallVoidMethod(btn, midAllCaps, JNI_FALSE);
        env->CallVoidMethod(btn, midTextSize, 2, static_cast<jfloat>(teksSp)); // 2 = SP
        env->CallVoidMethod(btn, midTextColor, static_cast<jint>(0xFFFFFFFFu));
        env->CallVoidMethod(btn, midBtnGravity, 17);
        env->CallVoidMethod(btn, midPadding, 0, 0, 0, 0);
        if (midMinW) env->CallVoidMethod(btn, midMinW, 0);
        if (midMinimumW) env->CallVoidMethod(btn, midMinimumW, 0);
        if (midMinH) env->CallVoidMethod(btn, midMinH, 0);
        if (midMinimumH) env->CallVoidMethod(btn, midMinimumH, 0);
        if (midFocus) env->CallVoidMethod(btn, midFocus, JNI_FALSE);
        if (midFocusTouch) env->CallVoidMethod(btn, midFocusTouch, JNI_FALSE);
        if (midClickable) env->CallVoidMethod(btn, midClickable, JNI_TRUE);
        if (gMidSetAlpha) env->CallVoidMethod(btn, gMidSetAlpha, static_cast<jfloat>(gAlphaSiap));

        jobject gd = env->NewObject(clsGD, midGDCtor);
        if (gd != nullptr && !cekErrorJNI(env, "new GradientDrawable"))
        {
            env->CallVoidMethod(gd, midGDShape, 0); // RECTANGLE
            env->CallVoidMethod(gd, midGDColor, static_cast<jint>(gWarnaIsi[i]));
            env->CallVoidMethod(gd, midGDStroke, tebalGarisPx, static_cast<jint>(gWarnaGaris[i]));
            env->CallVoidMethod(gd, midGDRadius, static_cast<jfloat>(sudutPx));
            if (midSetBg) env->CallVoidMethod(btn, midSetBg, gd);
            env->DeleteLocalRef(gd);
        }

        env->CallVoidMethod(btn, gMidSetChecked, JNI_FALSE);
        setTeksTombol(env, btn, gLabelSiap[i]);

        jobject llp = env->NewObject(clsLLP, midLLPCtor, ukuranPx, ukuranPx);
        if (llp != nullptr)
        {
            int mKanan = (!gTombol.susunanVertikal && i < JUMLAH_JUTSU - 1) ? marginAntarPx : 0;
            int mBawah = (gTombol.susunanVertikal && i < JUMLAH_JUTSU - 1) ? marginAntarPx : 0;
            env->CallVoidMethod(llp, midLLPMargins, 0, 0, mKanan, mBawah);
            env->CallVoidMethod(ll, midLLAddView, btn, llp);
            env->DeleteLocalRef(llp);
        }

        gBtnRef[i] = env->NewGlobalRef(btn);
        gDetikTerakhir[i] = 0;
        env->DeleteLocalRef(btn);
        ++jumlahTombolAktif;
    }

    if (jumlahTombolAktif == 0)
    {
        tulisLogTombol("Info: Semua jutsu nonaktif di JutsuPack.ini, tombol tidak ditampilkan.");
        env->DeleteLocalRef(ll);
        env->DeleteLocalRef(clsActivity);
        env->DeleteLocalRef(clsLL);
        env->DeleteLocalRef(clsLLP);
        env->DeleteLocalRef(clsFLP);
        env->DeleteLocalRef(clsToggle);
        env->DeleteLocalRef(clsGD);
        gTombolDibuat.store(true);
        return;
    }

    // Tempel ke Activity di sisi kanan (Gravity.TOP | Gravity.RIGHT = 48 | 5 = 53)
    jobject flp = env->NewObject(clsFLP, midFLPCtor, -2, -2, 53);
    if (flp != nullptr)
    {
        env->CallVoidMethod(flp, midFLPMargins, 0, marginAtasPx, marginKananPx, 0);
        env->CallVoidMethod(act, midAddContent, ll, flp);
        env->DeleteLocalRef(flp);
    }

    bool adaError = cekErrorJNI(env, "addContentView");
    if (!adaError)
    {
        gActivityRef = env->NewGlobalRef(act);
        gContainerRef = env->NewGlobalRef(ll);
        gTombolDibuat.store(true);
        // Aktifkan multi-touch (split) pada wadah tombol & semua ViewGroup induknya
        jclass clsVG = env->FindClass("android/view/ViewGroup");
        jclass clsVP = (!cekErrorJNI(env, "FindClass VG") && clsVG)
            ? env->FindClass("android/view/ViewParent") : nullptr;
        if (clsVP && !cekErrorJNI(env, "FindClass VP"))
        {
            jmethodID midSplit = env->GetMethodID(clsVG, "setMotionEventSplittingEnabled", "(Z)V");
            if (cekErrorJNI(env, "GetMethodID setSplit")) midSplit = nullptr;
            jmethodID midGetSplit = env->GetMethodID(clsVG, "isMotionEventSplittingEnabled", "()Z");
            if (cekErrorJNI(env, "GetMethodID isSplit")) midGetSplit = nullptr;
            jmethodID midGetParent = env->GetMethodID(clsVP, "getParent", "()Landroid/view/ViewParent;");
            if (cekErrorJNI(env, "GetMethodID getParent")) midGetParent = nullptr;

            if (midSplit && midGetParent)
            {
                jobject cur = env->NewLocalRef(ll);
                int lvl = 0;
                while (cur != nullptr && lvl < 12)
                {
                    if (env->IsInstanceOf(cur, clsVG) == JNI_TRUE)
                    {
                        int sebelum = -1;
                        if (midGetSplit != nullptr)
                        {
                            jboolean s = env->CallBooleanMethod(cur, midGetSplit);
                            if (!cekErrorJNI(env, "isSplit")) sebelum = (s == JNI_TRUE) ? 1 : 0;
                        }
                        env->CallVoidMethod(cur, midSplit, JNI_TRUE);
                        cekErrorJNI(env, "setSplit");

                        char logSp[96];
                        std::snprintf(logSp, sizeof(logSp), "MULTITOUCH lvl=%d splitSebelum=%d -> 1", lvl, sebelum);
                        tulisLogTombol(logSp);
                    }
                    jobject next = env->CallObjectMethod(cur, midGetParent);
                    if (cekErrorJNI(env, "getParent")) next = nullptr;
                    env->DeleteLocalRef(cur);
                    cur = next;
                    ++lvl;
                }
                if (cur != nullptr) env->DeleteLocalRef(cur);
            }
        }
        if (clsVG) env->DeleteLocalRef(clsVG);
        if (clsVP) env->DeleteLocalRef(clsVP);
        
        char buf[180];
        std::snprintf(buf, sizeof(buf),
            "BERHASIL membuat %d tombol! Layar=%dx%d DPI=%d UkuranPx=%d AtasPx=%d KananPx=%d",
            jumlahTombolAktif, wLayar, hLayar, dpi, ukuranPx, marginAtasPx, marginKananPx);
        tulisLogTombol(buf);
                if (wLayar > 0 && hLayar > 0)
        {
            int lebarLandscape = (wLayar >= hLayar) ? wLayar : hLayar;
            bool vertikal = gTombol.susunanVertikal;
            float uPx = static_cast<float>(ukuranPx);
            float padPx = uPx * 0.18f;

            int totalW = vertikal ? ukuranPx : 0;
            int totalH = vertikal ? 0 : ukuranPx;
            for (int i = 0; i < JUMLAH_JUTSU; ++i)
            {
                if (!aktifJutsu[i]) continue;
                int mKanan = (!vertikal && i < JUMLAH_JUTSU - 1) ? marginAntarPx : 0;
                int mBawah = (vertikal && i < JUMLAH_JUTSU - 1) ? marginAntarPx : 0;
                if (vertikal) totalH += ukuranPx + mBawah;
                else          totalW += ukuranPx + mKanan;
            }

            float curX = static_cast<float>(lebarLandscape - marginKananPx - totalW);
            float curY = static_cast<float>(marginAtasPx);
            for (int i = 0; i < JUMLAH_JUTSU; ++i)
            {
                if (!aktifJutsu[i]) continue;
                setKotakTombolIdx(i, curX, curY, curX + uPx, curY + uPx, padPx);

                char kotakBuf[128];
                std::snprintf(kotakBuf, sizeof(kotakBuf),
                              "KOTAK_UI[%d] x=%.0f..%.0f y=%.0f..%.0f pad=%.0f (%s)",
                              i, curX, curX + uPx, curY, curY + uPx,
                              (padPx < 12.0f) ? 12.0f : padPx,
                              vertikal ? "V" : "H");
                tulisLogTombol(kotakBuf);

                int mKanan = (!vertikal && i < JUMLAH_JUTSU - 1) ? marginAntarPx : 0;
                int mBawah = (vertikal && i < JUMLAH_JUTSU - 1) ? marginAntarPx : 0;
                if (vertikal) curY += static_cast<float>(ukuranPx + mBawah);
                else          curX += static_cast<float>(ukuranPx + mKanan);
            }
        }

                if (gBisaShowToast) aml->ShowToast(false, "Jutsu Pack v0.2: %d tombol aktif!", jumlahTombolAktif);

    }
    else
    {
        bersihkanRefTombol(env);
    }

    env->DeleteLocalRef(ll);
    env->DeleteLocalRef(clsActivity);
    env->DeleteLocalRef(clsLL);
    env->DeleteLocalRef(clsLLP);
    env->DeleteLocalRef(clsFLP);
    env->DeleteLocalRef(clsToggle);
    env->DeleteLocalRef(clsGD);
}

// ==========================================
// 5B. FUNGSI JURUS TAHAP 4 (SHUNSHIN)
// ==========================================
struct CVector
{
    float x;
    float y;
    float z;
};

using FnFindPlayerPed       = void* (*)(int);
using FnFindPlayerVehicle   = void* (*)(int, bool);
using FnFindPlayerCoors     = CVector (*)(int);
using FnFindPlayerHeading   = float (*)(int);
using FnTeleport            = void (*)(void*, CVector, std::uint8_t);
using FnFindGroundZ2D       = float (*)(float, float);
using FnFindGroundZ3D       = float (*)(float, float, float, bool*, void**);
using FnCreateFxSystem      = void* (*)(void*, const char*, CVector*, void*, std::uint8_t);
using FnPlayAndKill         = void (*)(void*);
using FnFindObjectsInRange  = void (*)(const CVector*, float, bool, short*, short, void**, bool, bool, bool, bool, bool);
using FnApplyMoveForce      = void (*)(void*, CVector);
using FnGenerateDamageEvent = void (*)(void*, void*, int, int, int, int);

using FnAddExplosion      = bool (*)(void*, void*, int, CVector, std::uint32_t, std::uint8_t, float, std::uint8_t);
using FnGetBoundCentre    = void (*)(void*, CVector*);
using FnApplyTurnForce    = void (*)(void*, CVector, CVector);

static std::atomic<bool> gMintaShunshin(false);
static std::atomic<bool> gMintaShinra(false);
static std::atomic<bool> gMintaKaton(false);
static bool gSudahLogFxShunshin = false;

static bool    gKatonAktifJalan   = false;
static CVector gKatonAwal         = { 0.0f, 0.0f, 0.0f };
static float   gKatonDx           = 0.0f;
static float   gKatonDy           = 0.0f;
static float   gKatonJarakAntar   = 3.5f;
static int     gKatonLangkah      = 0;
static int     gKatonTotal        = 0;
static double  gKatonWaktuBerikut = 0.0;
static int     gShinraSisaGelombang = 0;
static CVector gShinraPusat         = { 0.0f, 0.0f, 0.0f };
static float   gShinraRadiusAktif   = 10.0f;
static float   gShinraKekuatanAktif = 15.0f;
static double  gShinraWaktuBerikut  = 0.0;

using FnFxVoid    = void (*)(void*);
using FnFxRate    = void (*)(void*, float);
using FnFxDestroy = void (*)(void*, void*);
using FnGetAnimBlock        = void* (*)(const char*);
using FnGetAnimBlockIdx     = int   (*)(const char*);
using FnGetAnimFromBlock    = void* (*)(const char*, const void*);
using FnUncompressAnim      = void  (*)(void*);
using FnBlendAnimHier       = void* (*)(void*, void*, int, float);
using FnBlendAnimId         = void* (*)(void*, int, int, float);
using FnRpAnimClumpIsInit   = int   (*)(void*);
using FnRpAnimClumpGetAssoc = void* (*)(void*, const char*);
using FnAddAnimBlockRef     = void  (*)(int);

static FnGetAnimBlock        gFnGetAnimBlock        = nullptr;
static FnGetAnimBlockIdx     gFnGetAnimBlockIdx     = nullptr;
static FnGetAnimFromBlock    gFnGetAnimFromBlock    = nullptr;
static FnUncompressAnim      gFnUncompressAnim      = nullptr;
static FnBlendAnimHier       gFnBlendAnimHier       = nullptr;
static FnBlendAnimId         gFnBlendAnimId         = nullptr;
static FnRpAnimClumpIsInit   gFnRpAnimClumpIsInit   = nullptr;
static FnRpAnimClumpGetAssoc gFnRpAnimClumpGetAssoc = nullptr;
static FnAddAnimBlockRef     gFnAddAnimBlockRef     = nullptr;
static bool                  gSudahProbeAnim        = false;
struct JutsuVec2 { float x; float y; };

using FnRpAnimRemoveAssoc    = void      (*)(void*, unsigned int);
using FnRpAnimSetBlendDeltas = void      (*)(void*, unsigned int, float);
using FnTouchIsDown          = bool      (*)(int);
using FnTouchGetPos          = JutsuVec2 (*)(int);
using FnOSPointerNum         = int       (*)();

static FnRpAnimRemoveAssoc    gFnRpAnimRemoveAssoc    = nullptr;
static FnRpAnimSetBlendDeltas gFnRpAnimSetBlendDeltas = nullptr;
static FnTouchIsDown          gFnTouchIsDown          = nullptr;
static FnTouchGetPos          gFnTouchGetPos          = nullptr;
static FnOSPointerNum         gFnOSPointerNum         = nullptr;

static bool        gAnimJutsuAktif   = false;
static bool        gAnimSudahFade    = false;
static double      gAnimWaktuFade    = 0.0;
static double      gAnimWaktuHapus   = 0.0;
static const char* gAnimAktifNama    = nullptr;

static bool        gTouchWasDown[5]  = {};
static int         gTouchLogCount    = 0;
static bool        gTouchInitLogged  = false;
struct KotakTombol
{
    std::atomic<float> x1{0.0f}, y1{0.0f}, x2{0.0f}, y2{0.0f};
    std::atomic<float> pad{20.0f};
    std::atomic<bool>  siap{false};
};

static KotakTombol gKotakSHN;
static KotakTombol gKotakSNR;
static KotakTombol gKotakKTN;

static double gWaktuHitTombol[3] = { -100.0, -100.0, -100.0 };
static double gWaktuTouchTombol[3] = { -100.0, -100.0, -100.0 };
// Sesuaikan nilai cooldown multi-touch (detik) dengan CD masing-masing jurus
static double ambilCooldownJutsu(int idx)
{
    if (idx == 0) return static_cast<double>(gShunshin.cooldown);
    if (idx == 1) return static_cast<double>(gShinra.cooldown);
    if (idx == 2) return static_cast<double>(gKaton.cooldown);
    return 0.0;
}

static void setKotakTombol(KotakTombol& k, float x1, float y1, float x2, float y2, float padPx)
{
    float p = (padPx < 12.0f) ? 12.0f : padPx;
    k.x1.store(x1);
    k.y1.store(y1);
    k.x2.store(x2);
    k.y2.store(y2);
    k.pad.store(p);
    k.siap.store(true);
}
static void setKotakTombolIdx(int idx, float x1, float y1, float x2, float y2, float padPx)
{
    if (idx == 0)      setKotakTombol(gKotakSHN, x1, y1, x2, y2, padPx);
    else if (idx == 1) setKotakTombol(gKotakSNR, x1, y1, x2, y2, padPx);
    else if (idx == 2) setKotakTombol(gKotakKTN, x1, y1, x2, y2, padPx);
}
static bool dalamKotak(float x, float y, const KotakTombol& k)
{
    if (!k.siap.load()) return false;
    float p = k.pad.load();
    return (x >= (k.x1.load() - p) && x <= (k.x2.load() + p) &&
            y >= (k.y1.load() - p) && y <= (k.y2.load() + p));
}


static FnFindPlayerPed       gFnFindPlayerPed       = nullptr;
static FnFindPlayerVehicle   gFnFindPlayerVehicle   = nullptr;
static FnFindPlayerCoors     gFnFindPlayerCoors     = nullptr;
static FnFindPlayerHeading   gFnFindPlayerHeading   = nullptr;
static FnTeleport            gFnTeleport            = nullptr;
static FnFindGroundZ2D       gFnFindGroundZ2D       = nullptr;
static FnFindGroundZ3D       gFnFindGroundZ3D       = nullptr;
static void*                 gPtrFxMan              = nullptr;
static FnCreateFxSystem      gFnCreateFxSystem      = nullptr;
static FnPlayAndKill         gFnPlayAndKill         = nullptr;
static FnFindObjectsInRange  gFnFindObjectsInRange  = nullptr;
static FnApplyMoveForce      gFnApplyMoveForce      = nullptr;
static FnGenerateDamageEvent gFnGenerateDamageEvent = nullptr;
static FnAddExplosion      gFnAddExplosion      = nullptr;
static FnFxVoid       gFnFxPlay          = nullptr;
static FnFxVoid       gFnFxStop          = nullptr;
static FnFxVoid       gFnFxKill          = nullptr;
static FnFxRate       gFnFxRate          = nullptr;
static FnFxDestroy    gFnFxDestroy       = nullptr;
static FnTeleport     gFnTeleportEntity  = nullptr;
static std::uintptr_t gZtvBoat           = 0;
static std::uintptr_t gZtvPlane          = 0;
static std::uintptr_t gZtvHeli           = 0;
static std::uintptr_t gZtvBike           = 0;
static std::uintptr_t gZtvBmx            = 0;
static void*          gShinraFxAktif[24]  = {};
static int            gShinraFxJumlah     = 0;
static double         gShinraFxWaktuHapus = 0.0;

static FnGetBoundCentre    gFnGetBoundCentre    = nullptr;
static FnApplyTurnForce    gFnApplyTurnForce    = nullptr;
static std::uintptr_t      gZtvTrain            = 0;


static std::uintptr_t cariSimbolGTASA(void* handle, const char* nama)
{
    if (handle == nullptr || nama == nullptr) return 0;
    if (aml != nullptr) return aml->GetSym(handle, nama);
    return reinterpret_cast<std::uintptr_t>(dlsym(handle, nama));
}

static std::uintptr_t cariSimbolPilih(void* handle, const char* label, const char* const* daftar, int jumlah)
{
    for (int i = 0; i < jumlah; ++i)
    {
        std::uintptr_t addr = cariSimbolGTASA(handle, daftar[i]);
        if (addr != 0)
        {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "SIMBOL [ADA] %-19s -> %s", label, daftar[i]);
            tulisLogTombol(buf);
            return addr;
        }
    }
    char buf[120];
    std::snprintf(buf, sizeof(buf), "SIMBOL [NO ] %-19s", label);
    tulisLogTombol(buf);
    return 0;
}
static int scanSimbolAnimCallback(struct dl_phdr_info* info, size_t, void*)
{
    if (info == nullptr || info->dlpi_name == nullptr) return 0;
    if (std::strstr(info->dlpi_name, "libGTASA.so") == nullptr) return 0;

    if (info->dlpi_phdr == nullptr || info->dlpi_phnum == 0)
    {
        tulisLogTombol("ANIM_SYM GAGAL: phdr kosong.");
        return 1;
    }

    struct RentangMem { std::uintptr_t awal; std::uintptr_t akhir; };
    RentangMem seg[16] = {};
    int jmlSeg = 0;
    std::uintptr_t baseAddr = static_cast<std::uintptr_t>(info->dlpi_addr);
    std::uintptr_t dynAddr = 0;

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i)
    {
        const ElfW(Phdr)& ph = info->dlpi_phdr[i];
        std::uintptr_t s = baseAddr + static_cast<std::uintptr_t>(ph.p_vaddr);
        if (ph.p_type == PT_LOAD && (ph.p_flags & PF_R) != 0 && jmlSeg < 16)
        {
            seg[jmlSeg++] = { s, s + static_cast<std::uintptr_t>(ph.p_memsz) };
        }
        else if (ph.p_type == PT_DYNAMIC)
        {
            dynAddr = s;
        }
    }

    auto dalamRentang = [&](std::uintptr_t addr, std::size_t len) -> bool
    {
        for (int i = 0; i < jmlSeg; ++i)
        {
            if (addr >= seg[i].awal && addr <= seg[i].akhir && len <= (seg[i].akhir - addr))
                return true;
        }
        return false;
    };

    auto fixAddr = [&](std::uintptr_t p) -> std::uintptr_t
    {
        if (p == 0) return 0;
        if (dalamRentang(p, 1)) return p;
        if (p <= UINTPTR_MAX - baseAddr && dalamRentang(baseAddr + p, 1)) return baseAddr + p;
        return 0;
    };

    if (dynAddr == 0 || !dalamRentang(dynAddr, sizeof(ElfW(Dyn))))
    {
        tulisLogTombol("ANIM_SYM GAGAL: PT_DYNAMIC tidak terbaca.");
        return 1;
    }

    std::uintptr_t symtabRaw = 0;
    std::uintptr_t strtabRaw = 0;
    std::size_t strSz = 0;
    std::uintptr_t hashRaw = 0;
    std::uintptr_t gnuHashRaw = 0;

    const ElfW(Dyn)* dyn = reinterpret_cast<const ElfW(Dyn)*>(dynAddr);
    for (std::size_t k = 0; k < 256; ++k)
    {
        if (!dalamRentang(dynAddr + k * sizeof(ElfW(Dyn)), sizeof(ElfW(Dyn)))) break;
        if (dyn[k].d_tag == DT_NULL) break;
        switch (dyn[k].d_tag)
        {
            case DT_SYMTAB:   symtabRaw  = static_cast<std::uintptr_t>(dyn[k].d_un.d_ptr); break;
            case DT_STRTAB:   strtabRaw  = static_cast<std::uintptr_t>(dyn[k].d_un.d_ptr); break;
            case DT_STRSZ:    strSz      = static_cast<std::size_t>(dyn[k].d_un.d_val);    break;
            case DT_HASH:     hashRaw    = static_cast<std::uintptr_t>(dyn[k].d_un.d_ptr); break;
            case DT_GNU_HASH: gnuHashRaw = static_cast<std::uintptr_t>(dyn[k].d_un.d_ptr); break;
            default: break;
        }
    }

    std::uintptr_t symtabAddr  = fixAddr(symtabRaw);
    std::uintptr_t strtabAddr  = fixAddr(strtabRaw);
    std::uintptr_t hashAddr    = fixAddr(hashRaw);
    std::uintptr_t gnuHashAddr = fixAddr(gnuHashRaw);

    if (symtabAddr == 0 || strtabAddr == 0 || strSz == 0)
    {
        tulisLogTombol("ANIM_SYM GAGAL: SYMTAB/STRTAB tidak lengkap.");
        return 1;
    }

    std::uint32_t jmlSym = 0;
    if (hashAddr != 0 && dalamRentang(hashAddr, 8))
    {
        jmlSym = reinterpret_cast<const std::uint32_t*>(hashAddr)[1];
    }
    else if (gnuHashAddr != 0 && dalamRentang(gnuHashAddr, 16))
    {
        const std::uint32_t* gh = reinterpret_cast<const std::uint32_t*>(gnuHashAddr);
        std::uint32_t nbuckets  = gh[0];
        std::uint32_t symoffset = gh[1];
        std::uint32_t bloomSize = gh[2];
        std::uintptr_t bucketsAddr = gnuHashAddr + 16u +
            static_cast<std::uintptr_t>(bloomSize) * sizeof(ElfW(Addr));

        if (nbuckets > 0 && nbuckets < 200000u && bloomSize < 200000u &&
            dalamRentang(bucketsAddr, static_cast<std::size_t>(nbuckets) * 4u))
        {
            const std::uint32_t* buckets = reinterpret_cast<const std::uint32_t*>(bucketsAddr);
            std::uint32_t maxIdx = 0;
            for (std::uint32_t b = 0; b < nbuckets; ++b)
            {
                if (buckets[b] > maxIdx) maxIdx = buckets[b];
            }
            if (maxIdx < symoffset)
            {
                jmlSym = symoffset;
            }
            else
            {
                const std::uint32_t* chains = buckets + nbuckets;
                while (maxIdx < 200000u)
                {
                    std::uintptr_t ce = reinterpret_cast<std::uintptr_t>(&chains[maxIdx - symoffset]);
                    if (!dalamRentang(ce, 4u)) break;
                    std::uint32_t h = chains[maxIdx - symoffset];
                    ++maxIdx;
                    if ((h & 1u) != 0u) break;
                }
                jmlSym = maxIdx;
            }
        }
    }

    if (jmlSym == 0 || jmlSym > 200000u)
    {
        char errBuf[96];
        std::snprintf(errBuf, sizeof(errBuf), "ANIM_SYM GAGAL: jmlSym tidak valid (%u).", jmlSym);
        tulisLogTombol(errBuf);
        return 1;
    }

    int dicetak = 0;
    int dicetakTouch = 0;
    for (std::uint32_t i = 0; i < jmlSym; ++i)
    {
        std::uintptr_t entry = symtabAddr + static_cast<std::uintptr_t>(i) * sizeof(ElfW(Sym));
        if (!dalamRentang(entry, sizeof(ElfW(Sym)))) break;
        const ElfW(Sym)& sym = *reinterpret_cast<const ElfW(Sym)*>(entry);
        if (sym.st_shndx == SHN_UNDEF || sym.st_name == 0 || sym.st_name >= strSz) continue;

        std::uintptr_t strPtr = strtabAddr + static_cast<std::uintptr_t>(sym.st_name);
        std::size_t sisa = strSz - static_cast<std::size_t>(sym.st_name);
        std::size_t maxCek = (sisa < 256u) ? sisa : 256u;
        if (!dalamRentang(strPtr, maxCek)) continue;

        const char* nama = reinterpret_cast<const char*>(strPtr);
        if (std::memchr(nama, '\0', maxCek) == nullptr) continue;

        bool isStream =
            (std::strstr(nama, "CAnimManager") != nullptr) ||
            (std::strstr(nama, "AnimBlock") != nullptr) ||
            (std::strstr(nama, "LoadAnim") != nullptr) ||
            (std::strstr(nama, "IFP") != nullptr) ||
            (std::strstr(nama, "Ifp") != nullptr) ||
            (std::strstr(nama, "CStreaming") != nullptr &&
             (std::strstr(nama, "RequestModel") != nullptr ||
              std::strstr(nama, "LoadAllRequested") != nullptr ||
              std::strstr(nama, "LoadRequested") != nullptr ||
              std::strstr(nama, "SetModelIsDeletable") != nullptr ||
              std::strstr(nama, "RemoveModel") != nullptr ||
              std::strstr(nama, "HasModelLoaded") != nullptr ||
              std::strstr(nama, "aInfoForModel") != nullptr ||
              std::strstr(nama, "Anim") != nullptr ||
              std::strstr(nama, "Ifp") != nullptr ||
              std::strstr(nama, "IFP") != nullptr));

        if (isStream)
        {
            if (dicetak < 250)
            {
                char buf[320];
                std::snprintf(buf, sizeof(buf), "STREAM_SYM [t=%u] %s",
                              static_cast<unsigned>(sym.st_info & 0x0Fu), nama);
                tulisLogTombol(buf);
                ++dicetak;
            }
        }

        bool isTouch =
            (std::strstr(nama, "TouchInterface") != nullptr) ||
            (std::strstr(nama, "OS_Pointer") != nullptr) ||
            (std::strstr(nama, "Widget") != nullptr && std::strstr(nama, "Touch") != nullptr);

        if (isTouch && dicetakTouch < 250)
        {
            char buf[320];
            std::snprintf(buf, sizeof(buf), "TOUCH_SYM [t=%u] %s",
                          static_cast<unsigned>(sym.st_info & 0x0Fu), nama);
            tulisLogTombol(buf);
            ++dicetakTouch;
        }

    }

    char ringkas[128];
    std::snprintf(ringkas, sizeof(ringkas), "ANIM_SYM SELESAI: total=%u dicetak=%d touch=%d", jmlSym, dicetak, dicetakTouch);
    tulisLogTombol(ringkas);
    return 1;
}

static void dumpSimbolAnimGTASA()
{
    dl_iterate_phdr(scanSimbolAnimCallback, nullptr);
}


static void muatSimbolJurus(void* handle)
{
    const char* sPed[]      = { "_Z13FindPlayerPedi" };
    const char* sVeh[]      = { "_Z17FindPlayerVehicleib" };
    const char* sCoors[]    = { "_Z15FindPlayerCoorsi" };
    const char* sHeading[]  = { "_Z17FindPlayerHeadingi" };
    const char* sTp[]       = { "_ZN4CPed8TeleportE7CVectorh", "_ZN7CEntity8TeleportE7CVectorh" };
    const char* sGz2D[]     = { "_ZN6CWorld19FindGroundZForCoordEff" };
    const char* sGz3D[]     = { "_ZN6CWorld21FindGroundZFor3DCoordEfffPbPP7CEntity" };
    const char* sFxMan[]    = { "g_fxMan" };
    const char* sFxCreate[] = {
        "_ZN11FxManager_c14CreateFxSystemEPcP5RwV3dP11RwMatrixTagh",
        "_ZN11FxManager_c14CreateFxSystemEPKcP5RwV3dP11RwMatrixTagh",
        "_ZN11FxManager_c14CreateFxSystemEPcP5RwV3dP8RwMatrixh",
        "_ZN11FxManager_c14CreateFxSystemEPKcP5RwV3dP8RwMatrixh"
    };
    const char* sFxPlay[]   = { "_ZN10FxSystem_c11PlayAndKillEv", "_ZN8FxSystem11PlayAndKillEv" };
    const char* sRange[]    = { "_ZN6CWorld18FindObjectsInRangeERK7CVectorfbPssPP7CEntitybbbbb" };
    const char* sMoveF[]    = { "_ZN9CPhysical14ApplyMoveForceE7CVector" };
    const char* sDmg[]      = {
        "_ZN7CWeapon19GenerateDamageEventEP4CPedP7CEntity11eWeaponTypei14ePedPieceTypesi",
        "_ZN7CWeapon19GenerateDamageEventEP4CPedP7CEntity11eWeaponTypej14ePedPieceTypesi"
    };
    // Probe tambahan untuk Tahap 5 (Shinra) & Tahap 6 (Katon)
    const char* sExp[]      = {
        "_ZN10CExplosion12AddExplosionEP7CEntityS1_14eExplosionType7CVectorjhfh",
        "_ZN10CExplosion12AddExplosionEP7CEntityS1_j7CVectorjhfh"
    };
    const char* sFireMan[]  = { "gFireManager" };
    const char* sFireEnt[]  = { "_ZN12CFireManager9StartFireEP7CEntityS1_fhjh" };
    const char* sFireVec[]  = { "_ZN12CFireManager9StartFireE7CVectorffhjh" };
    const char* sTurnF[]    = { "_ZN9CPhysical14ApplyTurnForceE7CVectorS0_" };

    gFnFindPlayerPed       = reinterpret_cast<FnFindPlayerPed>(cariSimbolPilih(handle, "FindPlayerPed", sPed, 1));
    gFnFindPlayerVehicle   = reinterpret_cast<FnFindPlayerVehicle>(cariSimbolPilih(handle, "FindPlayerVehicle", sVeh, 1));
    gFnFindPlayerCoors     = reinterpret_cast<FnFindPlayerCoors>(cariSimbolPilih(handle, "FindPlayerCoors", sCoors, 1));
    gFnFindPlayerHeading   = reinterpret_cast<FnFindPlayerHeading>(cariSimbolPilih(handle, "FindPlayerHeading", sHeading, 1));
    gFnTeleport            = reinterpret_cast<FnTeleport>(cariSimbolPilih(handle, "Teleport", sTp, 2));
    gFnFindGroundZ2D       = reinterpret_cast<FnFindGroundZ2D>(cariSimbolPilih(handle, "FindGroundZ2D", sGz2D, 1));
    gFnFindGroundZ3D       = reinterpret_cast<FnFindGroundZ3D>(cariSimbolPilih(handle, "FindGroundZ3D", sGz3D, 1));
    gPtrFxMan              = reinterpret_cast<void*>(cariSimbolPilih(handle, "g_fxMan", sFxMan, 1));
    gFnCreateFxSystem      = reinterpret_cast<FnCreateFxSystem>(cariSimbolPilih(handle, "CreateFxSystem", sFxCreate, 4));
    gFnPlayAndKill         = reinterpret_cast<FnPlayAndKill>(cariSimbolPilih(handle, "PlayAndKill", sFxPlay, 2));
    gFnFindObjectsInRange  = reinterpret_cast<FnFindObjectsInRange>(cariSimbolPilih(handle, "FindObjectsInRange", sRange, 1));
    gFnApplyMoveForce      = reinterpret_cast<FnApplyMoveForce>(cariSimbolPilih(handle, "ApplyMoveForce", sMoveF, 1));
    gFnGenerateDamageEvent = reinterpret_cast<FnGenerateDamageEvent>(cariSimbolPilih(handle, "GenerateDamageEvent", sDmg, 2));

        gFnAddExplosion = reinterpret_cast<FnAddExplosion>(cariSimbolPilih(handle, "AddExplosion", sExp, 2));
    const char* sBoundC[] = {
        "_ZNK7CEntity14GetBoundCentreER7CVector",
        "_ZN7CEntity14GetBoundCentreER7CVector"
    };
    gFnGetBoundCentre = reinterpret_cast<FnGetBoundCentre>(cariSimbolPilih(handle, "GetBoundCentre", sBoundC, 2));
    (void)cariSimbolPilih(handle, "gFireManager(probe)", sFireMan, 1);
    gFnApplyTurnForce = reinterpret_cast<FnApplyTurnForce>(cariSimbolPilih(handle, "ApplyTurnForce", sTurnF, 1));
    const char* sZtvTrain[] = { "_ZTV6CTrain" };
    gZtvTrain = cariSimbolPilih(handle, "ZTV_CTrain", sZtvTrain, 1);
        // Probe kontrol FX cepat-hilang, teleport, & tipe kendaraan
        const char* sFxPlayOnly[] = { "_ZN10FxSystem_c4PlayEv" };

    const char* sFxStop[]    = { "_ZN10FxSystem_c4StopEv" };
    const char* sFxKill[]    = { "_ZN10FxSystem_c4KillEv" };
    const char* sFxRate[]    = { "_ZN10FxSystem_c11SetRateMultEf" };
    const char* sFxDestroy[] = { "_ZN11FxManager_c15DestroyFxSystemEP10FxSystem_c" };

        gFnFxPlay    = reinterpret_cast<FnFxVoid>(cariSimbolPilih(handle, "FxPlay", sFxPlayOnly, 1));
    gFnFxStop    = reinterpret_cast<FnFxVoid>(cariSimbolPilih(handle, "FxStop", sFxStop, 1));
    gFnFxKill    = reinterpret_cast<FnFxVoid>(cariSimbolPilih(handle, "FxKill", sFxKill, 1));
    gFnFxRate    = reinterpret_cast<FnFxRate>(cariSimbolPilih(handle, "FxRate", sFxRate, 1));
    gFnFxDestroy = reinterpret_cast<FnFxDestroy>(cariSimbolPilih(handle, "FxDestroy", sFxDestroy, 1));

    const char* sTpEnt[] = { "_ZN7CEntity8TeleportE7CVectorh" };
    gFnTeleportEntity = reinterpret_cast<FnTeleport>(cariSimbolPilih(handle, "TpEntity", sTpEnt, 1));

    const char* sZtvBoat[]  = { "_ZTV5CBoat" };
    const char* sZtvPlane[] = { "_ZTV6CPlane" };
    const char* sZtvHeli[]  = { "_ZTV5CHeli" };
    const char* sZtvBike[]  = { "_ZTV5CBike" };
    const char* sZtvBmx[]   = { "_ZTV4CBmx" };
    gZtvBoat  = cariSimbolPilih(handle, "ZTV_CBoat", sZtvBoat, 1);
    gZtvPlane = cariSimbolPilih(handle, "ZTV_CPlane", sZtvPlane, 1);
    gZtvHeli  = cariSimbolPilih(handle, "ZTV_CHeli", sZtvHeli, 1);
    gZtvBike  = cariSimbolPilih(handle, "ZTV_CBike", sZtvBike, 1);
    gZtvBmx   = cariSimbolPilih(handle, "ZTV_CBmx", sZtvBmx, 1);
    /*
    // Probe simbol animasi ped (aman: hanya mencatat [ADA] / [NO ])
    const char* sAnimBlend[] = {
        "_ZN12CAnimManager16BlendAnimationEP8RpClumpP13AnimBlendHierf",
        "_ZN12CAnimManager16BlendAnimationEP8RpClumpijff",
        "_ZN12CAnimManager14AddAnimationEP8RpClumpP13AnimBlendHierf"
    };
    gFnSetAnimBlend = reinterpret_cast<FnSetAnimBlend>(
        cariSimbolPilih(handle, "AnimBlend", sAnimBlend, 3));

    const char* sAnimAssoc[] = {
        "_ZN19CAnimBlendAssocGroup11CopyAnimationsEP8RpClump",
        "_ZN12CAnimManager22GetAnimGroupNameIndexEPKc"
    };
    gFnGetAnimAssoc = reinterpret_cast<FnGetAnimAssoc>(
        cariSimbolPilih(handle, "AnimAssoc", sAnimAssoc, 2));

    // Probe penanda nama animasi target di log (tidak dieksekusi langsung)
    const char* sAnimJump[]  = { "JUMP_launch_R" };
    const char* sAnimRiot[]  = { "RIOT_ANGRY" };
    const char* sAnimFight[] = { "FightC_G" };
    (void)cariSimbolPilih(handle, "Anim_JUMP_launch_R", sAnimJump, 1);
    (void)cariSimbolPilih(handle, "Anim_RIOT_ANGRY", sAnimRiot, 1);
    (void)cariSimbolPilih(handle, "Anim_FightC_G", sAnimFight, 1);
    */
    dumpSimbolAnimGTASA();

    const char* sAnimGetBlk[]    = { "_ZN12CAnimManager17GetAnimationBlockEPKc" };
    const char* sAnimGetBlkIdx[] = { "_ZN12CAnimManager22GetAnimationBlockIndexEPKc" };
    const char* sAnimGetFrom[]   = { "_ZN12CAnimManager12GetAnimationEPKcPK10CAnimBlock" };
    const char* sAnimUncomp[]    = { "_ZN12CAnimManager19UncompressAnimationEP19CAnimBlendHierarchy" };
    const char* sAnimBlendH[]    = { "_ZN12CAnimManager14BlendAnimationEP7RpClumpP19CAnimBlendHierarchyif" };
    const char* sAnimBlendId[]   = { "_ZN12CAnimManager14BlendAnimationEP7RpClump12AssocGroupId11AnimationIdf" };
    const char* sAnimClumpInit[] = { "_Z29RpAnimBlendClumpIsInitializedP7RpClump" };
    const char* sAnimGetAssoc[]  = { "_Z30RpAnimBlendClumpGetAssociationP7RpClumpPKc" };
    const char* sAnimAddRef[]    = { "_ZN12CAnimManager15AddAnimBlockRefEi" };

    gFnGetAnimBlock        = reinterpret_cast<FnGetAnimBlock>(cariSimbolPilih(handle, "AnimGetBlock", sAnimGetBlk, 1));
    gFnGetAnimBlockIdx     = reinterpret_cast<FnGetAnimBlockIdx>(cariSimbolPilih(handle, "AnimGetBlockIdx", sAnimGetBlkIdx, 1));
    gFnGetAnimFromBlock    = reinterpret_cast<FnGetAnimFromBlock>(cariSimbolPilih(handle, "AnimGetFromBlk", sAnimGetFrom, 1));
    gFnUncompressAnim      = reinterpret_cast<FnUncompressAnim>(cariSimbolPilih(handle, "AnimUncompress", sAnimUncomp, 1));
    gFnBlendAnimHier       = reinterpret_cast<FnBlendAnimHier>(cariSimbolPilih(handle, "AnimBlendHier", sAnimBlendH, 1));
    gFnBlendAnimId         = reinterpret_cast<FnBlendAnimId>(cariSimbolPilih(handle, "AnimBlendId", sAnimBlendId, 1));
    gFnRpAnimClumpIsInit   = reinterpret_cast<FnRpAnimClumpIsInit>(cariSimbolPilih(handle, "AnimClumpInit", sAnimClumpInit, 1));
    gFnRpAnimClumpGetAssoc = reinterpret_cast<FnRpAnimClumpGetAssoc>(cariSimbolPilih(handle, "AnimGetAssoc", sAnimGetAssoc, 1));
    gFnAddAnimBlockRef     = reinterpret_cast<FnAddAnimBlockRef>(cariSimbolPilih(handle, "AnimAddBlockRef", sAnimAddRef, 1));

                
    
    const char* sAnimRemove[]   = { "_Z34RpAnimBlendClumpRemoveAssociationsP7RpClumpj" };
    const char* sAnimSetDelta[] = { "_Z30RpAnimBlendClumpSetBlendDeltasP7RpClumpjf" };
    const char* sTouchDown[]    = { "_ZN15CTouchInterface11IsTouchDownEi" };
    const char* sTouchPos[]     = { "_ZN15CTouchInterface16GetTouchPositionEi" };
    const char* sOSPtrNum[]     = { "_Z19OS_PointerGetNumberv" };

    gFnRpAnimRemoveAssoc    = reinterpret_cast<FnRpAnimRemoveAssoc>(cariSimbolPilih(handle, "AnimRemoveAssoc", sAnimRemove, 1));
    gFnRpAnimSetBlendDeltas = reinterpret_cast<FnRpAnimSetBlendDeltas>(cariSimbolPilih(handle, "AnimSetDelta", sAnimSetDelta, 1));
    gFnTouchIsDown          = reinterpret_cast<FnTouchIsDown>(cariSimbolPilih(handle, "TouchIsDown", sTouchDown, 1));
    gFnTouchGetPos          = reinterpret_cast<FnTouchGetPos>(cariSimbolPilih(handle, "TouchGetPos", sTouchPos, 1));
    gFnOSPointerNum         = reinterpret_cast<FnOSPointerNum>(cariSimbolPilih(handle, "OSPointerNum", sOSPtrNum, 1));
    
    
}

static bool munculkanAsapShunshin(const CVector& pos)
{
    if (gPtrFxMan == nullptr || gFnCreateFxSystem == nullptr || gFnPlayAndKill == nullptr)
        return false;
    CVector p = pos;
    void* fx = gFnCreateFxSystem(gPtrFxMan, "riot_smoke", &p, nullptr, 1);
    if (fx == nullptr)
        fx = gFnCreateFxSystem(gPtrFxMan, "prt_smokeII_3_expand", &p, nullptr, 1);
    if (fx != nullptr)
    {
        gFnPlayAndKill(fx);
        return true;
    }
    return false;
}
static bool apakahKereta(void* ent);
static float hitungZTanah(float x, float y, float zRef);

static bool apakahVtable(void* ent, std::uintptr_t ztvBase)
{
    if (ent == nullptr || ztvBase == 0) return false;
    std::uintptr_t vptr = *reinterpret_cast<std::uintptr_t*>(ent);
    return (vptr > ztvBase && vptr <= ztvBase + 0x40);
}
static bool bacaMemAman(std::uintptr_t addr, void* outBuf, std::size_t len)
{
    if (addr == 0 || outBuf == nullptr || len == 0) return false;
    int pfd[2] = { -1, -1 };
    if (pipe(pfd) != 0) return false;
    ssize_t w = write(pfd[1], reinterpret_cast<const void*>(addr), len);
    bool ok = false;
    if (w == static_cast<ssize_t>(len))
    {
        ssize_t r = read(pfd[0], outBuf, len);
        ok = (r == static_cast<ssize_t>(len));
    }
    close(pfd[0]);
    close(pfd[1]);
    return ok;
}

static void* ambilClumpCJAman(void* cj, bool catatLog)
{
    if (cj == nullptr) return nullptr;

    std::uintptr_t clumpAddr = 0;
    if (!bacaMemAman(reinterpret_cast<std::uintptr_t>(cj) + 0x20, &clumpAddr, sizeof(clumpAddr)))
    {
        if (catatLog) tulisLogTombol("ANIM_SKIP: gagal baca cj+0x20");
        return nullptr;
    }

    unsigned char hdr[4] = {};
    if ((clumpAddr & 7u) != 0 ||
        (clumpAddr & 0x00FFFFFFFFFFFFFFULL) <= 0x10000ULL ||
        !bacaMemAman(clumpAddr, hdr, sizeof(hdr)) ||
        hdr[0] != 2 || hdr[1] != 0)
    {
        if (catatLog) tulisLogTombol("ANIM_SKIP: pointer cj+0x20 bukan RpClump valid");
        return nullptr;
    }

    void* clump = reinterpret_cast<void*>(clumpAddr);
    if (gFnRpAnimClumpIsInit != nullptr && gFnRpAnimClumpIsInit(clump) == 0)
    {
        if (catatLog) tulisLogTombol("ANIM_SKIP: RpClump belum terinisialisasi");
        return nullptr;
    }
    return clump;
}

static float gAnimFadeDelta = -6.0f;

static void mainkanAnimJikaJalanKaki(void* cj, const char* namaBlok, const char* namaAnim,
                                     double durTahanOverride = 0.0, float fadeDelta = -6.0f)

{
    if (cj == nullptr || namaBlok == nullptr || namaAnim == nullptr) return;
    if (gFnGetAnimBlock == nullptr || gFnGetAnimFromBlock == nullptr || gFnBlendAnimHier == nullptr)
        return;

    void* veh = (gFnFindPlayerVehicle != nullptr)
        ? gFnFindPlayerVehicle(0, false)
        : nullptr;
    if (veh != nullptr) return;

    void* clump = ambilClumpCJAman(cj, true);
    if (clump == nullptr) return;

    void* blk = gFnGetAnimBlock(namaBlok);
    if (blk == nullptr)
    {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "ANIM_SKIP: blok '%s' NULL", namaBlok);
        tulisLogTombol(buf);
        return;
    }

    unsigned char bLoaded = 0;
    if (!bacaMemAman(reinterpret_cast<std::uintptr_t>(blk) + 0x10, &bLoaded, 1) || bLoaded == 0)
    {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "ANIM_SKIP: blok '%s' belum loaded", namaBlok);
        tulisLogTombol(buf);
        return;
    }

    void* hier = gFnGetAnimFromBlock(namaAnim, blk);
    if (hier == nullptr)
    {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "ANIM_SKIP: %s/%s NULL", namaBlok, namaAnim);
        tulisLogTombol(buf);
        return;
    }

    // Bersihkan animasi partial lama jika masih aktif agar tidak menumpuk
    if (gAnimJutsuAktif && gFnRpAnimRemoveAssoc != nullptr)
    {
        gFnRpAnimRemoveAssoc(clump, 0x10u);
        gAnimJutsuAktif = false;
        gAnimSudahFade  = false;
        gAnimAktifNama  = nullptr;
    }

    if (gFnUncompressAnim != nullptr)
    {
        gFnUncompressAnim(hier);
    }

    float durasi = 0.0f;
    unsigned char rawDur[4] = {};
    if (bacaMemAman(reinterpret_cast<std::uintptr_t>(hier) + 0x18, rawDur, 4))
    {
        std::memcpy(&durasi, rawDur, 4);
    }

    constexpr int kFlagsAnim = 0x10;
    constexpr float kBlendDelta = 12.0f;
    void* assoc = gFnBlendAnimHier(clump, hier, kFlagsAnim, kBlendDelta);

    double durTahanLog = 0.0;
    if (assoc != nullptr)
    {
        double skrg = waktuSekarangDetik();
        double durTahan = (durasi >= 0.10f && durasi <= 2.50f)
            ? (static_cast<double>(durasi) * 0.80)
            : 0.35;
        if (durTahanOverride > 0.0) durTahan = durTahanOverride;
        durTahanLog = durTahan;
        gAnimJutsuAktif = true;
        gAnimSudahFade = false;
        gAnimAktifNama = namaAnim;
        gAnimFadeDelta = fadeDelta;
        gAnimWaktuFade = skrg + durTahan;
        gAnimWaktuHapus = gAnimWaktuFade + 0.24;
    }

    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "ANIM_PLAY %s/%s dur=%.2fs fadeAt=%.2fs assoc=0x%llX flags=0x%X",
                  namaBlok, namaAnim, durasi, durTahanLog,
                  static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(assoc)),
                  kFlagsAnim);
    tulisLogTombol(buf);

}

static void prosesStopAnimJutsu(double sekarang)
{
    if (!gAnimJutsuAktif) return;
    if (!gAnimSudahFade && sekarang < gAnimWaktuFade) return;

    void* cj = (gFnFindPlayerPed != nullptr) ? gFnFindPlayerPed(0) : nullptr;
    void* clump = ambilClumpCJAman(cj, false);
    if (clump == nullptr)
    {
        gAnimJutsuAktif = false;
        gAnimSudahFade  = false;
        gAnimAktifNama  = nullptr;
        return;
    }

    void* cekAssoc = (gFnRpAnimClumpGetAssoc != nullptr && gAnimAktifNama != nullptr)
        ? gFnRpAnimClumpGetAssoc(clump, gAnimAktifNama)
        : nullptr;

    if (cekAssoc == nullptr)
    {
        gAnimJutsuAktif = false;
        gAnimSudahFade  = false;
        gAnimAktifNama  = nullptr;
        tulisLogTombol("ANIM_STOP: sudah selesai/batal sendiri");
        return;
    }

    if (!gAnimSudahFade)
    {
        gAnimSudahFade = true;
        if (gFnRpAnimSetBlendDeltas != nullptr)
        {
            gFnRpAnimSetBlendDeltas(clump, 0x10u, gAnimFadeDelta);
            char fadeBuf[96];
            std::snprintf(fadeBuf, sizeof(fadeBuf), "ANIM_STOP: mulai fade-out (0x10, %.1f)", gAnimFadeDelta);
            tulisLogTombol(fadeBuf);

            return;
        }
        gAnimWaktuHapus = sekarang;
    }

    if (sekarang >= gAnimWaktuHapus)
    {
        if (gFnRpAnimRemoveAssoc != nullptr)
        {
            gFnRpAnimRemoveAssoc(clump, 0x10u);
        }
        void* cekAkhir = (gFnRpAnimClumpGetAssoc != nullptr && gAnimAktifNama != nullptr)
            ? gFnRpAnimClumpGetAssoc(clump, gAnimAktifNama)
            : nullptr;

        char buf[160];
        std::snprintf(buf, sizeof(buf), "ANIM_STOP: removed 0x10 (cek=0x%llX)",
                      static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(cekAkhir)));
        tulisLogTombol(buf);

        gAnimJutsuAktif = false;
        gAnimSudahFade  = false;
        gAnimAktifNama  = nullptr;
    }
}

static void prosesProbeTouch(double sekarang)
{
    if (!gTombolDibuat.load()) return;
    if (gFnTouchIsDown == nullptr || gFnTouchGetPos == nullptr) return;
    if (gFnFindPlayerPed == nullptr || gFnFindPlayerPed(0) == nullptr) return;

    int nPtr = (gFnOSPointerNum != nullptr) ? gFnOSPointerNum() : -1;
    if (!gTouchInitLogged)
    {
        gTouchInitLogged = true;
        char initBuf[96];
        std::snprintf(initBuf, sizeof(initBuf), "TOUCH_INIT nPtr=%d", nPtr);
        tulisLogTombol(initBuf);
    }

    for (int i = 0; i < 5; ++i)
    {
        bool down = gFnTouchIsDown(i);
        if (down && !gTouchWasDown[i])
        {
            JutsuVec2 pos = gFnTouchGetPos(i);
            if (gTouchLogCount < 60)
            {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "TOUCH_DOWN idx=%d x=%.1f y=%.1f nPtr=%d",
                              i, pos.x, pos.y, nPtr);
                tulisLogTombol(buf);
                ++gTouchLogCount;
            }

            int hitIdx = -1;
            float bestDist2 = 1e30f;
            const KotakTombol* semuaKotak[JUMLAH_JUTSU] = { &gKotakSHN, &gKotakSNR, &gKotakKTN };
            for (int k = 0; k < JUMLAH_JUTSU; ++k)
            {
                if (!dalamKotak(pos.x, pos.y, *semuaKotak[k])) continue;
                float cx = 0.5f * (semuaKotak[k]->x1.load() + semuaKotak[k]->x2.load());
                float cy = 0.5f * (semuaKotak[k]->y1.load() + semuaKotak[k]->y2.load());
                float ddx = pos.x - cx;
                float ddy = pos.y - cy;
                float dist2 = ddx * ddx + ddy * ddy;
                if (dist2 < bestDist2)
                {
                    bestDist2 = dist2;
                    hitIdx = k;
                }
            }

            if (hitIdx >= 0)
            {
                double cd = ambilCooldownJutsu(hitIdx);
                double jedaMin = (cd > 0.06) ? cd : 0.06;
                if (sekarang >= gCooldownSampai[hitIdx] &&
                    sekarang - gWaktuTouchTombol[hitIdx] >= jedaMin)
                {
                    gWaktuTouchTombol[hitIdx] = sekarang;
                    gCooldownSampai[hitIdx] = sekarang + cd;
                    ++gJumlahKetuk[hitIdx];
                    if (gBisaDoVibro) aml->DoVibro(25);

                    if (hitIdx == 0)      { tulisLogTombol("TOUCH_HIT: SHN (multi-touch)"); gMintaShunshin.store(true); }
                    else if (hitIdx == 1) { tulisLogTombol("TOUCH_HIT: SNR (multi-touch)"); gMintaShinra.store(true); }
                    else if (hitIdx == 2) { tulisLogTombol("TOUCH_HIT: KTN (multi-touch)"); gMintaKaton.store(true); }
                }
            }
        }
        gTouchWasDown[i] = down;
    }
}

          
static void jalankanShunshin()
{
    if (!gShunshin.aktif) return;
    if (!gFnFindPlayerPed || !gFnFindPlayerCoors || !gFnFindPlayerHeading || !gFnTeleport)
    {
        tulisLogTombol("SHUNSHIN GAGAL: simbol dasar belum lengkap.");
        return;
    }

    void* cj = gFnFindPlayerPed(0);
    if (cj == nullptr) return;

    void* veh = (gFnFindPlayerVehicle != nullptr) ? gFnFindPlayerVehicle(0, false) : nullptr;
    CVector posAwal = gFnFindPlayerCoors(0);
    float arah = gFnFindPlayerHeading(0);
    float dx = -std::sin(arah);
    float dy = std::cos(arah);
    float jarak = batasiFloat(gShunshin.jarak, 2.0f, 80.0f);

    float tx = posAwal.x + dx * jarak;
    float ty = posAwal.y + dy * jarak;

    if (veh != nullptr)
    {
        if (apakahKereta(veh))
        {
            tulisLogTombol("SHUNSHIN skip: kereta (CTrain) tidak diteleport.");
            return;
        }
        if (apakahVtable(veh, gZtvPlane))
        {
            tulisLogTombol("SHUNSHIN skip: pesawat (CPlane) agar tidak stall.");
            return;
        }
        if (gFnTeleportEntity == nullptr)
        {
            tulisLogTombol("SHUNSHIN GAGAL: TpEntity belum dimuat.");
            return;
        }

        bool isBoat = apakahVtable(veh, gZtvBoat);
        bool isHeli = apakahVtable(veh, gZtvHeli);
        float tz = (isBoat || isHeli) ? (posAwal.z + 0.15f) : (hitungZTanah(tx, ty, posAwal.z) + 0.9f);
        CVector posAkhir = { tx, ty, tz };
        gFnTeleportEntity(veh, posAkhir, 0);

        char logBuf[160];
        std::snprintf(logBuf, sizeof(logBuf),
            "SHUNSHIN VEH OK: (%.1f,%.1f,%.1f) -> (%.1f,%.1f,%.1f) boat=%d heli=%d",
            posAwal.x, posAwal.y, posAwal.z, posAkhir.x, posAkhir.y, posAkhir.z, isBoat ? 1 : 0, isHeli ? 1 : 0);
        tulisLogTombol(logBuf);
        return;
    }

    // Jalan kaki (kabut dimatikan sementara)
    float tz = hitungZTanah(tx, ty, posAwal.z) + 0.35f;
    CVector posAkhir = { tx, ty, tz };
    gFnTeleport(cj, posAkhir, 0);
    mainkanAnimJikaJalanKaki(cj, "bomber", "BOM_Plant_Crouch_Out", 0.45, -5.5f);


    char logBuf[160];
    std::snprintf(logBuf, sizeof(logBuf),
        "SHUNSHIN OK: (%.1f,%.1f,%.1f) -> (%.1f,%.1f,%.1f)",
        posAwal.x, posAwal.y, posAwal.z, posAkhir.x, posAkhir.y, posAkhir.z);
    tulisLogTombol(logBuf);
}

static float hitungZTanah(float x, float y, float zRef)
{
    bool adaTanah = false;
    void* entTanah = nullptr;
    if (gFnFindGroundZ3D != nullptr)
    {
        float gz = gFnFindGroundZ3D(x, y, zRef + 2.5f, &adaTanah, &entTanah);
        if (adaTanah && std::fabs(gz - zRef) <= 15.0f)
            return gz;
    }
    if (gFnFindGroundZ2D != nullptr)
    {
        float gz2 = gFnFindGroundZ2D(x, y);
        if (std::fabs(gz2 - zRef) <= 10.0f)
            return gz2;
    }
    return zRef;
}

static bool munculkanAsapGelombang(const CVector& pos)
{
    if (gPtrFxMan == nullptr || gFnCreateFxSystem == nullptr)
        return false;
    CVector p = pos;
    void* fx = gFnCreateFxSystem(gPtrFxMan, "cement", &p, nullptr, 1);
    if (fx == nullptr)
        fx = gFnCreateFxSystem(gPtrFxMan, "wallbust", &p, nullptr, 1);
    if (fx == nullptr)
        fx = gFnCreateFxSystem(gPtrFxMan, "riot_smoke", &p, nullptr, 1);
    if (fx == nullptr)
        fx = gFnCreateFxSystem(gPtrFxMan, "prt_smokeII_3_expand", &p, nullptr, 1);
    if (fx == nullptr)
        return false;

    if (gFnFxRate != nullptr) gFnFxRate(fx, 2.2f);
    if (gFnFxPlay != nullptr)
    {
        gFnFxPlay(fx);
        if (gShinraFxJumlah < 24)
        {
            gShinraFxAktif[gShinraFxJumlah++] = fx;
            gShinraFxWaktuHapus = waktuSekarangDetik() + 0.45;
        }
        return true;
    }
    if (gFnPlayAndKill != nullptr)
    {
        gFnPlayAndKill(fx);
        return true;
    }
    return false;
}

static void prosesHapusAsapShinra(double sekarang)
{
    if (gShinraFxJumlah <= 0) return;
    if (sekarang < gShinraFxWaktuHapus) return;
    for (int i = 0; i < gShinraFxJumlah; ++i)
    {
        void* fx = gShinraFxAktif[i];
        if (fx != nullptr)
        {
            if (gFnFxStop != nullptr) gFnFxStop(fx);
            if (gFnFxKill != nullptr) gFnFxKill(fx);
            if (gFnFxDestroy != nullptr && gPtrFxMan != nullptr) gFnFxDestroy(gPtrFxMan, fx);
            gShinraFxAktif[i] = nullptr;
        }
    }
    gShinraFxJumlah = 0;
}

static bool apakahKereta(void* ent)
{
    if (ent == nullptr) return false;
    std::uintptr_t vptr = *reinterpret_cast<std::uintptr_t*>(ent);
    if (gZtvTrain != 0 && vptr > gZtvTrain && vptr <= gZtvTrain + 0x40)
        return true;
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(vptr), &info) != 0 && info.dli_sname != nullptr)
    {
        if (std::strcmp(info.dli_sname, "_ZTV6CTrain") == 0)
            return true;
    }
    return false;
}

static bool hitungArahRadial(void* ent, const CVector& pusat, float radiusBatas, float fallbackSudut,
                             float* outAx, float* outAy, float* outJarak, CVector* outPos)
{
    float ax = std::cos(fallbackSudut);
    float ay = std::sin(fallbackSudut);
    float jarak = radiusBatas * 0.5f;
    bool dapat = false;

    if (gFnGetBoundCentre != nullptr)
    {
        CVector pe = { pusat.x, pusat.y, pusat.z };
        gFnGetBoundCentre(ent, &pe);
        float dx = pe.x - pusat.x;
        float dy = pe.y - pusat.y;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len <= radiusBatas + 6.0f)
        {
            if (outPos != nullptr) *outPos = pe;
            if (len > 0.05f)
            {
                ax = dx / len;
                ay = dy / len;
                jarak = len;
                dapat = true;
            }
            else if (gFnFindPlayerHeading != nullptr)
            {
                // Berimpit dengan CJ -> dorong lurus ke depan arah hadap CJ
                float arah = gFnFindPlayerHeading(0);
                ax = -std::sin(arah);
                ay = std::cos(arah);
                jarak = 0.2f;
                dapat = true;
            }
        }
    }

    if (outAx != nullptr) *outAx = ax;
    if (outAy != nullptr) *outAy = ay;
    if (outJarak != nullptr) *outJarak = jarak;
    return dapat;
}

static void jalankanShinra()
{
    if (!gShinra.aktif) return;
    if (!gFnFindPlayerPed || !gFnFindPlayerCoors)
    {
        tulisLogTombol("SHINRA GAGAL: simbol dasar belum lengkap.");
        return;
    }

    void* cj = gFnFindPlayerPed(0);
    if (cj == nullptr) return;
    void* vehPlayer = (gFnFindPlayerVehicle != nullptr) ? gFnFindPlayerVehicle(0, false) : nullptr;
    mainkanAnimJikaJalanKaki(cj, "riot", "RIOT_ANGRY", 0.60, -6.0f);
    
    CVector posAwal = gFnFindPlayerCoors(0);
    float radius = batasiFloat(gShinra.radius, 2.0f, 80.0f);
    float kekuatan = batasiFloat(gShinra.kekuatan, 1.0f, 150.0f);
// Di luar /* ... */ (misalnya di atas blok dorongan / sebelum snprintf SHINRA OK)
constexpr float kPi = 3.14159265f;
int fxOk = 0;
int totalTitikFx = 0;
    
/*
    // Efek gelombang asap melingkar (tambah cincin luar jika radius besar)
    int fxOk = 0;
    int totalTitikFx = 0;
    constexpr float kPi = 3.14159265f;
    auto spawnCincin = [&](float rCincin, int jumlahTitik)
    {
        for (int s = 0; s < jumlahTitik; ++s)
        {
            float sudut = (2.0f * kPi * static_cast<float>(s)) / static_cast<float>(jumlahTitik);
            float tx = posAwal.x + std::cos(sudut) * rCincin;
            float ty = posAwal.y + std::sin(sudut) * rCincin;
            CVector pFx = { tx, ty, hitungZTanah(tx, ty, posAwal.z) + 0.35f };
            if (munculkanAsapGelombang(pFx)) ++fxOk;
            ++totalTitikFx;
        }
    };
    spawnCincin(batasiFloat(radius * 0.25f, 2.2f, 4.0f), 8);
    if (radius >= 18.0f)
    {
        spawnCincin(batasiFloat(radius * 0.45f, 6.0f, 12.0f), 8);
    }
*/
    int kenaPed = 0;
    int kenaVeh = 0;
    int skipTrain = 0;
    int kenaObj = 0;
    int modeArah = 0;

    if (gFnFindObjectsInRange != nullptr)
    {
        // 1) NPC (bPeds=true) -> angkat tipis + WEAPON_EXPLOSION + dorong
        void* daftarPed[64] = {};
        short jumlahPed = 0;
        gFnFindObjectsInRange(&posAwal, radius, false, &jumlahPed, 64, daftarPed, false, false, true, false, false);
        if (jumlahPed > 64) jumlahPed = 64;

        for (int i = 0; i < static_cast<int>(jumlahPed); ++i)
        {
            void* ent = daftarPed[i];
            if (ent == nullptr || ent == cj) continue;

            float ax = 0.0f, ay = 0.0f, jarak = 0.0f;
            CVector pe = { posAwal.x, posAwal.y, posAwal.z };
            float sudutFb = (2.0f * kPi * static_cast<float>(i)) /
                static_cast<float>(jumlahPed > 0 ? jumlahPed : 1);
            bool dapatArah = hitungArahRadial(ent, posAwal, radius, sudutFb, &ax, &ay, &jarak, &pe);
            if (dapatArah) modeArah = 1;

            float skalaJarak = batasiFloat(1.15f - (jarak / radius) * 0.45f, 0.65f, 1.15f);

            // Angkat tipis sebelum ApplyMoveForce agar ground-stick ped terlepas
            if (dapatArah && gFnTeleport != nullptr)
            {
                CVector angkat = { pe.x, pe.y, pe.z + 0.45f };
                gFnTeleport(ent, angkat, 0);
            }
            if (gFnGenerateDamageEvent != nullptr)
            {
                // WEAPON_EXPLOSION (51), damage 55, torso (3) -> picu reaksi terpental
                gFnGenerateDamageEvent(ent, cj, 51, 55, 3, 0);
            }
            if (gFnApplyMoveForce != nullptr)
            {
                float fPed = kekuatan * 1.15f * skalaJarak;
                CVector gaya = { ax * fPed, ay * fPed, fPed * 0.78f };
                gFnApplyMoveForce(ent, gaya);
            }
            ++kenaPed;
        }

        // 2) Kendaraan (bVehicles=true) -> dorong kuat + torsi putar, KECUALI kereta (CTrain)
        void* daftarVeh[48] = {};
        short jumlahVeh = 0;
        gFnFindObjectsInRange(&posAwal, radius, false, &jumlahVeh, 48, daftarVeh, false, true, false, false, false);
        if (jumlahVeh > 48) jumlahVeh = 48;

        for (int i = 0; i < static_cast<int>(jumlahVeh); ++i)
        {
            void* ent = daftarVeh[i];
            if (ent == nullptr || ent == vehPlayer) continue;
            if (apakahKereta(ent))
            {
                ++skipTrain;
                continue;
            }

            float ax = 0.0f, ay = 0.0f, jarak = 0.0f;
            float sudutFb = (2.0f * kPi * static_cast<float>(i)) /
                static_cast<float>(jumlahVeh > 0 ? jumlahVeh : 1);
            if (hitungArahRadial(ent, posAwal, radius, sudutFb, &ax, &ay, &jarak, nullptr))
                modeArah = 1;

            float skalaJarak = batasiFloat(1.15f - (jarak / radius) * 0.45f, 0.65f, 1.15f);

            if (gFnApplyMoveForce != nullptr)
            {
                float kVeh = kekuatan * 42.0f * skalaJarak;
                CVector gaya = { ax * kVeh, ay * kVeh, kekuatan * 22.0f * skalaJarak };
                gFnApplyMoveForce(ent, gaya);

                if (gFnApplyTurnForce != nullptr)
                {
                    CVector torsi = { ax * (kVeh * 0.25f), ay * (kVeh * 0.25f), 0.0f };
                    CVector titik = { 0.0f, 0.0f, 0.65f };
                    gFnApplyTurnForce(ent, torsi, titik);
                }
            }
            ++kenaVeh;
        }

        // 3) Objek dinamis (bObjects=true: kotak, tong, kerucut, properti pecah, dll.)
        void* daftarObj[64] = {};
        short jumlahObj = 0;
        gFnFindObjectsInRange(&posAwal, radius, false, &jumlahObj, 64, daftarObj, false, false, false, true, false);
        if (jumlahObj > 64) jumlahObj = 64;

        for (int i = 0; i < static_cast<int>(jumlahObj); ++i)
        {
            void* ent = daftarObj[i];
            if (ent == nullptr) continue;

            float ax = 0.0f, ay = 0.0f, jarak = 0.0f;
            float sudutFb = (2.0f * kPi * static_cast<float>(i)) /
                static_cast<float>(jumlahObj > 0 ? jumlahObj : 1);
            if (hitungArahRadial(ent, posAwal, radius, sudutFb, &ax, &ay, &jarak, nullptr))
                modeArah = 1;

            float skalaJarak = batasiFloat(1.15f - (jarak / radius) * 0.45f, 0.65f, 1.15f);

            if (gFnApplyMoveForce != nullptr)
            {
                float kObj = kekuatan * 5.5f * skalaJarak;
                CVector gaya = { ax * kObj, ay * kObj, kekuatan * 2.8f * skalaJarak };
                gFnApplyMoveForce(ent, gaya);

                if (gFnApplyTurnForce != nullptr)
                {
                    CVector torsi = { ax * (kObj * 0.30f), ay * (kObj * 0.30f), 0.0f };
                    CVector titik = { 0.0f, 0.0f, 0.4f };
                    gFnApplyTurnForce(ent, torsi, titik);
                }
            }
            ++kenaObj;
        }
    }

    // 1 gelombang dorongan susulan tipis khusus NPC (tanpa double damage)
    gShinraPusat = posAwal;
    gShinraRadiusAktif = radius;
    gShinraKekuatanAktif = kekuatan;
    gShinraSisaGelombang = 1;
    gShinraWaktuBerikut = waktuSekarangDetik() + 0.04;

    char logBuf[180];
    std::snprintf(logBuf, sizeof(logBuf),
        "SHINRA OK: r=%.1f f=%.1f ped=%d veh=%d(skipTr=%d) obj=%d fx=%d/%d radial=%d",
        radius, kekuatan, kenaPed, kenaVeh, skipTrain, kenaObj, fxOk, totalTitikFx, modeArah);
    tulisLogTombol(logBuf);
}

static void prosesGelombangShinra(double sekarang)
{
    if (gShinraSisaGelombang <= 0) return;
    if (sekarang < gShinraWaktuBerikut) return;
    if (!gFnFindPlayerPed || !gFnFindObjectsInRange || !gFnApplyMoveForce)
    {
        gShinraSisaGelombang = 0;
        return;
    }

    void* cj = gFnFindPlayerPed(0);
    constexpr float kPi = 3.14159265f;
    void* daftarPed[64] = {};
    short jumlahPed = 0;
    gFnFindObjectsInRange(&gShinraPusat, gShinraRadiusAktif, false, &jumlahPed, 64, daftarPed, false, false, true, false, false);
    if (jumlahPed > 64) jumlahPed = 64;

    for (int i = 0; i < static_cast<int>(jumlahPed); ++i)
    {
        void* ent = daftarPed[i];
        if (ent == nullptr || ent == cj) continue;

        float ax = 0.0f, ay = 0.0f, jarak = 0.0f;
        float sudutFb = (2.0f * kPi * static_cast<float>(i)) /
            static_cast<float>(jumlahPed > 0 ? jumlahPed : 1);
        hitungArahRadial(ent, gShinraPusat, gShinraRadiusAktif, sudutFb, &ax, &ay, &jarak, nullptr);

        float skalaJarak = batasiFloat(1.1f - (jarak / gShinraRadiusAktif) * 0.45f, 0.55f, 1.1f);
        float fSusulan = gShinraKekuatanAktif * 0.85f * skalaJarak;
        CVector gaya = { ax * fSusulan, ay * fSusulan, fSusulan * 0.55f };
        gFnApplyMoveForce(ent, gaya);
    }

    --gShinraSisaGelombang;
    gShinraWaktuBerikut = sekarang + 0.04;
}


static void mulaiKaton(double sekarang)
{
    if (!gKaton.aktif) return;
    if (!gFnFindPlayerPed || !gFnFindPlayerCoors || !gFnFindPlayerHeading || !gFnAddExplosion)
    {
        tulisLogTombol("KATON GAGAL: simbol dasar/AddExplosion belum lengkap.");
        return;
    }

    void* cj = gFnFindPlayerPed(0);
    if (cj == nullptr) return;

    CVector posAwal = gFnFindPlayerCoors(0);
    float arah = gFnFindPlayerHeading(0);

    gKatonAwal = posAwal;
    gKatonDx = -std::sin(arah);
    gKatonDy = std::cos(arah);
    gKatonLangkah = 0;
    gKatonTotal = batasiInt(gKaton.jumlahLedakan, 1, 10);
    gKatonJarakAntar = batasiFloat(gKaton.jarakAntar, 1.5f, 10.0f);
    gKatonWaktuBerikut = sekarang + 0.35;
    gKatonAktifJalan = true;
    mainkanAnimJikaJalanKaki(cj, "fight_c", "FightC_G", 0.55, -6.0f);
    
    char logBuf[140];
    std::snprintf(logBuf, sizeof(logBuf),
        "KATON MULAI: %d ledakan, jarak=%.1f, dir=(%.2f,%.2f)",
        gKatonTotal, gKatonJarakAntar, gKatonDx, gKatonDy);
    tulisLogTombol(logBuf);
}

static void prosesRantaiKaton(double sekarang)
{
    if (!gKatonAktifJalan) return;
    if (sekarang < gKatonWaktuBerikut) return;

    if (!gFnFindPlayerPed || !gFnAddExplosion)
    {
        gKatonAktifJalan = false;
        return;
    }
    void* cj = gFnFindPlayerPed(0);
    if (cj == nullptr)
    {
        gKatonAktifJalan = false;
        return;
    }

    float jarak = 5.5f + static_cast<float>(gKatonLangkah) * gKatonJarakAntar;
    float lx = gKatonAwal.x + gKatonDx * jarak;
    float ly = gKatonAwal.y + gKatonDy * jarak;
    float lz = hitungZTanah(lx, ly, gKatonAwal.z) + 0.6f;
    CVector posLedak = { lx, ly, lz };

    // 1 = EXPLOSION_MOLOTOV (api menyebar), ledakan terakhir 2 = EXPLOSION_ROCKET (bola api besar)
    int tipe = (gKatonLangkah == gKatonTotal - 1) ? 2 : 1;
    gFnAddExplosion(nullptr, cj, tipe, posLedak, 0u, 1, 0.4f, 0);

    ++gKatonLangkah;
    if (gKatonLangkah >= gKatonTotal)
    {
        gKatonAktifJalan = false;
        tulisLogTombol("KATON SELESAI!");
    }
    else
    {
        gKatonWaktuBerikut = sekarang + 0.12;
    }
}


static int gPrevKotak[JUMLAH_JUTSU][4] = {
    { -1, -1, -1, -1 },
    { -1, -1, -1, -1 },
    { -1, -1, -1, -1 }
};
static bool gSudahLogDecor = false;

static void sinkronKotakTombolDiUI(JNIEnv* env)
{
    if (env == nullptr || !gTombolDibuat.load()) return;

    static bool sSudahCariViewMid = false;
    static jmethodID sMidLocScreen = nullptr;
    static jmethodID sMidLocWin = nullptr;
    static jmethodID sMidGetW = nullptr;
    static jmethodID sMidGetH = nullptr;
    static jmethodID sMidActWin = nullptr;
    static jmethodID sMidGetDecor = nullptr;

    if (!sSudahCariViewMid)
    {
        sSudahCariViewMid = true;
        jclass clsView = env->FindClass("android/view/View");
        if (!cekErrorJNI(env, "FindClass View") && clsView != nullptr)
        {
            sMidLocScreen = env->GetMethodID(clsView, "getLocationOnScreen", "([I)V");
            if (cekErrorJNI(env, "get getLocationOnScreen")) sMidLocScreen = nullptr;
            sMidLocWin = env->GetMethodID(clsView, "getLocationInWindow", "([I)V");
            if (cekErrorJNI(env, "get getLocationInWindow")) sMidLocWin = nullptr;
            sMidGetW = env->GetMethodID(clsView, "getWidth", "()I");
            if (cekErrorJNI(env, "get getWidth")) sMidGetW = nullptr;
            sMidGetH = env->GetMethodID(clsView, "getHeight", "()I");
            if (cekErrorJNI(env, "get getHeight")) sMidGetH = nullptr;
            env->DeleteLocalRef(clsView);
        }
        if (gActivityRef != nullptr)
        {
            jclass clsAct = env->GetObjectClass(gActivityRef);
            if (!cekErrorJNI(env, "GetObjectClass act") && clsAct != nullptr)
            {
                sMidActWin = env->GetMethodID(clsAct, "getWindow", "()Landroid/view/Window;");
                if (cekErrorJNI(env, "get getWindow")) sMidActWin = nullptr;
                env->DeleteLocalRef(clsAct);
            }
        }
        jclass clsWin = env->FindClass("android/view/Window");
        if (!cekErrorJNI(env, "FindClass Window") && clsWin != nullptr)
        {
            sMidGetDecor = env->GetMethodID(clsWin, "getDecorView", "()Landroid/view/View;");
            if (cekErrorJNI(env, "get getDecorView")) sMidGetDecor = nullptr;
            env->DeleteLocalRef(clsWin);
        }
    }

    if (sMidLocScreen == nullptr || sMidGetW == nullptr || sMidGetH == nullptr) return;

    jintArray arr = env->NewIntArray(2);
    if (arr == nullptr || cekErrorJNI(env, "NewIntArray(2)")) return;

    if (!gSudahLogDecor && gActivityRef != nullptr && sMidActWin != nullptr && sMidGetDecor != nullptr)
    {
        jobject win = env->CallObjectMethod(gActivityRef, sMidActWin);
        if (!cekErrorJNI(env, "getWindow") && win != nullptr)
        {
            jobject decor = env->CallObjectMethod(win, sMidGetDecor);
            if (!cekErrorJNI(env, "getDecorView") && decor != nullptr)
            {
                jint dw = env->CallIntMethod(decor, sMidGetW);
                jint dh = env->CallIntMethod(decor, sMidGetH);
                if (!cekErrorJNI(env, "decor size") && dw > 0 && dh > 0)
                {
                    gSudahLogDecor = true;
                    jint dScr[2] = { 0, 0 };
                    jint dWin[2] = { 0, 0 };
                    env->CallVoidMethod(decor, sMidLocScreen, arr);
                    if (!cekErrorJNI(env, "decor locScreen")) env->GetIntArrayRegion(arr, 0, 2, dScr);
                    if (sMidLocWin != nullptr)
                    {
                        env->CallVoidMethod(decor, sMidLocWin, arr);
                        if (!cekErrorJNI(env, "decor locWin")) env->GetIntArrayRegion(arr, 0, 2, dWin);
                    }
                    char dBuf[160];
                    std::snprintf(dBuf, sizeof(dBuf),
                                  "DECOR_UI size=%dx%d scr=(%d,%d) win=(%d,%d)",
                                  static_cast<int>(dw), static_cast<int>(dh),
                                  static_cast<int>(dScr[0]), static_cast<int>(dScr[1]),
                                  static_cast<int>(dWin[0]), static_cast<int>(dWin[1]));
                    tulisLogTombol(dBuf);
                }
                env->DeleteLocalRef(decor);
            }
            env->DeleteLocalRef(win);
        }
    }

    for (int i = 0; i < JUMLAH_JUTSU; ++i)
    {
        jobject btn = gBtnRef[i];
        if (btn == nullptr) continue;

        jint w = env->CallIntMethod(btn, sMidGetW);
        jint h = env->CallIntMethod(btn, sMidGetH);
        if (cekErrorJNI(env, "btn size") || w <= 0 || h <= 0) continue;

        jint scr[2] = { 0, 0 };
        env->CallVoidMethod(btn, sMidLocScreen, arr);
        if (cekErrorJNI(env, "btn locScreen")) continue;
        env->GetIntArrayRegion(arr, 0, 2, scr);

        if (scr[0] != gPrevKotak[i][0] || scr[1] != gPrevKotak[i][1] ||
            w != gPrevKotak[i][2] || h != gPrevKotak[i][3])
        {
            gPrevKotak[i][0] = static_cast<int>(scr[0]);
            gPrevKotak[i][1] = static_cast<int>(scr[1]);
            gPrevKotak[i][2] = static_cast<int>(w);
            gPrevKotak[i][3] = static_cast<int>(h);

            jint wloc[2] = { 0, 0 };
            if (sMidLocWin != nullptr)
            {
                env->CallVoidMethod(btn, sMidLocWin, arr);
                if (!cekErrorJNI(env, "btn locWin")) env->GetIntArrayRegion(arr, 0, 2, wloc);
            }

            float x1 = static_cast<float>(scr[0]);
            float y1 = static_cast<float>(scr[1]);
            float x2 = static_cast<float>(scr[0] + w);
            float y2 = static_cast<float>(scr[1] + h);
            float minDim = static_cast<float>((w < h) ? w : h);
            float padPx = minDim * 0.18f;
            setKotakTombolIdx(i, x1, y1, x2, y2, padPx);

            char kBuf[192];
            std::snprintf(kBuf, sizeof(kBuf),
                          "KOTAK_REAL[%d] scr=(%d,%d) win=(%d,%d) sz=%dx%d -> x=%.0f..%.0f y=%.0f..%.0f pad=%.0f",
                          i, static_cast<int>(scr[0]), static_cast<int>(scr[1]),
                          static_cast<int>(wloc[0]), static_cast<int>(wloc[1]),
                          static_cast<int>(w), static_cast<int>(h),
                          x1, x2, y1, y2, (padPx < 12.0f) ? 12.0f : padPx);
            tulisLogTombol(kBuf);
        }
    }

    env->DeleteLocalRef(arr);
}

static void pollTombolDiUI(void* /*data*/)
{
    LepasTaskGuard lepas;
    if (aml == nullptr || !gTombolDibuat.load()) return;

    JNIEnv* env = aml->GetJNIEnvironment();
    if (env == nullptr || !gMidIsChecked || !gMidSetChecked) return;

    sinkronKotakTombolDiUI(env);

    double sekarang = waktuSekarangDetik();
    float cooldownJutsu[JUMLAH_JUTSU] = { gShunshin.cooldown, gShinra.cooldown, gKaton.cooldown };

    for (int i = 0; i < JUMLAH_JUTSU; ++i)
    {
        jobject btn = gBtnRef[i];
        if (btn == nullptr) continue;

                static jmethodID sMidIsPressed = nullptr;
        static bool sSudahCariPressed = false;
        if (!sSudahCariPressed)
        {
            sSudahCariPressed = true;
            jclass clsBtnTmp = env->GetObjectClass(btn);
            if (!cekErrorJNI(env, "GetObjectClass btn") && clsBtnTmp != nullptr)
            {
                sMidIsPressed = env->GetMethodID(clsBtnTmp, "isPressed", "()Z");
                if (cekErrorJNI(env, "get isPressed")) sMidIsPressed = nullptr;
                env->DeleteLocalRef(clsBtnTmp);
            }
        }

        jboolean dicek = env->CallBooleanMethod(btn, gMidIsChecked);
        if (cekErrorJNI(env, "isChecked")) continue;

        jboolean ditekan = JNI_FALSE;
        if (sMidIsPressed != nullptr)
        {
            ditekan = env->CallBooleanMethod(btn, sMidIsPressed);
            if (cekErrorJNI(env, "isPressed")) ditekan = JNI_FALSE;
        }

        if (dicek == JNI_TRUE || ditekan == JNI_TRUE)
        {
            if (dicek == JNI_TRUE)
            {
                env->CallVoidMethod(btn, gMidSetChecked, JNI_FALSE);
                cekErrorJNI(env, "setChecked(false)");
            }
            

            if (sekarang >= gCooldownSampai[i])
            {
                gCooldownSampai[i] = sekarang + static_cast<double>(cooldownJutsu[i]);
                ++gJumlahKetuk[i];

                                if (gBisaDoVibro) aml->DoVibro(25);
                
                                                if (i == 0)
                {
                    gMintaShunshin.store(true);
                }
                else if (i == 1)
                {
                    gMintaShinra.store(true);
                }
                else if (i == 2)
                {
                    gMintaKaton.store(true);
                }



                char buf[140];
                std::snprintf(buf, sizeof(buf), "TOMBOL DIKETUK: %s (total #%d, CD=%.1fs)",
                    gNamaJutsu[i], gJumlahKetuk[i], cooldownJutsu[i]);
                tulisLogTombol(buf);
            }
        }

        // Hitung & perbarui tampilan cooldown hanya saat angka detiknya berubah
        double sisa = gCooldownSampai[i] - sekarang;
        int detikTampil = (sisa >= 0.5) ? static_cast<int>(std::ceil(sisa)) : 0;
        if (detikTampil != gDetikTerakhir[i])
        {
            gDetikTerakhir[i] = detikTampil;
            if (detikTampil > 0)
            {
                char labelCd[16];
                std::snprintf(labelCd, sizeof(labelCd), "%ds", detikTampil);
                setTeksTombol(env, btn, labelCd);
                if (gMidSetAlpha) env->CallVoidMethod(btn, gMidSetAlpha, static_cast<jfloat>(gAlphaSiap * 0.45f));
            }
            else
            {
                setTeksTombol(env, btn, gLabelSiap[i]);
                if (gMidSetAlpha) env->CallVoidMethod(btn, gMidSetAlpha, static_cast<jfloat>(gAlphaSiap));
            }
        }
    }
}

// =======================================================
// 6. HOOK CGame::Process() (DETAK JANTUNG GAME)
// =======================================================
static bool gSudahProbeStream = false;

static void probeBlokStreaming()
{
    if (gSudahProbeStream) return;
    if (gFnFindPlayerPed == nullptr || gFnFindPlayerPed(0) == nullptr) return;
    gSudahProbeStream = true;

    void* handle = (aml != nullptr) ? aml->GetLibHandle("libGTASA.so") : nullptr;
    if (handle == nullptr) handle = dlopen("libGTASA.so", RTLD_NOLOAD);
    if (handle == nullptr)
    {
        tulisLogTombol("STREAM_LOAD GAGAL: handle libGTASA.so NULL");
        return;
    }

    auto ambilSym = [handle](const char* s) -> std::uintptr_t {
        std::uintptr_t addr = (aml != nullptr) ? aml->GetSym(handle, s) : 0;
        if (addr == 0) addr = reinterpret_cast<std::uintptr_t>(dlsym(handle, s));
        return addr;
    };

    using FnGetBlkIdx = int (*)(const char*);
    using FnGetBlk    = void* (*)(const char*);
    using FnGetRefs   = int (*)(int);
    using FnAddRef    = void (*)(int);
    using FnReqModel  = void (*)(int, int);
    using FnLoadAll   = void (*)(bool);

    auto fnGetBlkIdx = reinterpret_cast<FnGetBlkIdx>(ambilSym("_ZN12CAnimManager22GetAnimationBlockIndexEPKc"));
    auto fnGetBlk    = reinterpret_cast<FnGetBlk>(ambilSym("_ZN12CAnimManager17GetAnimationBlockEPKc"));
    auto fnGetRefs   = reinterpret_cast<FnGetRefs>(ambilSym("_ZN12CAnimManager21GetNumRefsToAnimBlockEi"));
    auto fnAddRef    = reinterpret_cast<FnAddRef>(ambilSym("_ZN12CAnimManager15AddAnimBlockRefEi"));
    auto fnReqModel  = reinterpret_cast<FnReqModel>(ambilSym("_ZN10CStreaming12RequestModelEii"));
    auto fnLoadAll   = reinterpret_cast<FnLoadAll>(ambilSym("_ZN10CStreaming22LoadAllRequestedModelsEb"));
    auto pNumBlk     = reinterpret_cast<int*>(ambilSym("_ZN12CAnimManager16ms_numAnimBlocksE"));
    std::uintptr_t infoBase = ambilSym("_ZN10CStreaming16ms_aInfoForModelE");

    int numBlk = -1;
    if (pNumBlk != nullptr) bacaMemAman(reinterpret_cast<std::uintptr_t>(pNumBlk), &numBlk, sizeof(numBlk));

    std::uint32_t reqOp[4] = {};
    if (fnReqModel != nullptr && bacaMemAman(reinterpret_cast<std::uintptr_t>(fnReqModel), reqOp, sizeof(reqOp)))
    {
        char dBuf[160];
        std::snprintf(dBuf, sizeof(dBuf),
                      "STREAM_DIAG numBlk=%d infoBase=0x%llX req=%d load=%d reqOp=%08X,%08X,%08X,%08X",
                      numBlk, static_cast<unsigned long long>(infoBase),
                      (fnReqModel != nullptr) ? 1 : 0, (fnLoadAll != nullptr) ? 1 : 0,
                      static_cast<unsigned>(reqOp[0]), static_cast<unsigned>(reqOp[1]),
                      static_cast<unsigned>(reqOp[2]), static_cast<unsigned>(reqOp[3]));
        tulisLogTombol(dBuf);
    }
    else
    {
        char dBuf[128];
        std::snprintf(dBuf, sizeof(dBuf),
                      "STREAM_DIAG numBlk=%d infoBase=0x%llX req=%d load=%d",
                      numBlk, static_cast<unsigned long long>(infoBase),
                      (fnReqModel != nullptr) ? 1 : 0, (fnLoadAll != nullptr) ? 1 : 0);
        tulisLogTombol(dBuf);
    }
    // Resolver universal: baca ms_aInfoForModel live (GOT) + cari base ID IFP dinamis
    const char* infoSrc = "sym";
    std::uintptr_t setDelAddr = ambilSym("_ZN10CStreaming19SetModelIsDeletableEi");
    if (setDelAddr != 0)
    {
        std::uintptr_t cleanSetDel = setDelAddr & 0x00FFFFFFFFFFFFFFULL;
        std::uint32_t op[4] = {};
        if (bacaMemAman(cleanSetDel, op, sizeof(op)) &&
            (op[0] & 0x9F000000u) == 0x90000000u &&
            (op[1] & 0xFFC00000u) == 0xF9400000u)
        {
            std::uint32_t rd = op[0] & 0x1Fu;
            std::uint32_t rn = (op[1] >> 5) & 0x1Fu;
            if (rd == rn && rd != 31u)
            {
                std::int64_t immlo = static_cast<std::int64_t>((op[0] >> 29) & 0x3u);
                std::int64_t immhi = static_cast<std::int64_t>((op[0] >> 5) & 0x7FFFFu);
                std::int64_t imm = (immhi << 2) | immlo;
                if (imm & (1LL << 20)) imm -= (1LL << 21);
                std::uintptr_t page = static_cast<std::uintptr_t>(
                    static_cast<std::int64_t>(cleanSetDel & ~static_cast<std::uintptr_t>(0xFFFu)) + (imm << 12));
                std::uintptr_t ldrOff = static_cast<std::uintptr_t>((op[1] >> 10) & 0xFFFu) * 8u;
                std::uintptr_t ptrVal = 0;
                if (bacaMemAman(page + ldrOff, &ptrVal, sizeof(ptrVal)))
                {
                    std::uintptr_t cleanPtr = ptrVal & 0x00FFFFFFFFFFFFFFULL;
                    if (cleanPtr > 0x10000ULL && (cleanPtr & 3u) == 0u)
                    {
                        unsigned char r400[20] = {}, r411[20] = {};
                        bool ok400 = bacaMemAman(cleanPtr + 400u * 20u, r400, 20);
                        bool ok411 = bacaMemAman(cleanPtr + 411u * 20u, r411, 20);
                        std::uint32_t cd400 = 0, cd411 = 0;
                        if (ok400) std::memcpy(&cd400, r400 + 12, 4);
                        if (ok411) std::memcpy(&cd411, r411 + 12, 4);
                        if ((ok400 && cd400 > 0 && cd400 < 50000u && r400[7] < 16u && r400[16] <= 4u) ||
                            (ok411 && cd411 > 0 && cd411 < 50000u && r411[7] < 16u && r411[16] <= 4u))
                        {
                            infoBase = cleanPtr;
                            infoSrc = "got";
                        }
                    }
                }
            }
        }
    }

    int iPed = (fnGetBlkIdx != nullptr) ? fnGetBlkIdx("ped") : -1;
    int iBom = (fnGetBlkIdx != nullptr) ? fnGetBlkIdx("bomber") : -1;
    int iFtc = (fnGetBlkIdx != nullptr) ? fnGetBlkIdx("fight_c") : -1;
    int iRio = (fnGetBlkIdx != nullptr) ? fnGetBlkIdx("riot") : -1;

    int scanBlk = (numBlk > 0) ? ((numBlk <= 512) ? numBlk : 512) : 160;
    if (iBom >= scanBlk) scanBlk = iBom + 1;
    if (iFtc >= scanBlk) scanBlk = iFtc + 1;
    if (iRio >= scanBlk) scanBlk = iRio + 1;
    if (scanBlk > 512) scanBlk = 512;

    static unsigned char blkLoaded[512];
    bool blkStrideOk = false;
    if (fnGetBlk != nullptr && iPed == 0 && iBom > 0 && iFtc > 0 && iRio > 0)
    {
        std::uintptr_t pPed = reinterpret_cast<std::uintptr_t>(fnGetBlk("ped")) & 0x00FFFFFFFFFFFFFFULL;
        std::uintptr_t pBom = reinterpret_cast<std::uintptr_t>(fnGetBlk("bomber")) & 0x00FFFFFFFFFFFFFFULL;
        std::uintptr_t pFtc = reinterpret_cast<std::uintptr_t>(fnGetBlk("fight_c")) & 0x00FFFFFFFFFFFFFFULL;
        std::uintptr_t pRio = reinterpret_cast<std::uintptr_t>(fnGetBlk("riot")) & 0x00FFFFFFFFFFFFFFULL;
        if (pPed != 0 && pBom > pPed && pFtc > pPed && pRio > pPed &&
            (pBom - pPed) == static_cast<std::uintptr_t>(iBom) * 32u &&
            (pFtc - pPed) == static_cast<std::uintptr_t>(iFtc) * 32u &&
            (pRio - pPed) == static_cast<std::uintptr_t>(iRio) * 32u)
        {
            blkStrideOk = true;
            for (int k = 0; k < scanBlk; ++k)
            {
                unsigned char ld = 0;
                blkLoaded[k] = bacaMemAman(pPed + static_cast<std::uintptr_t>(k) * 32u + 0x10u, &ld, 1)
                    ? static_cast<unsigned char>(ld ? 1 : 0) : 255u;
            }
        }
    }

    int bestBase = -1, bestScore = -1, secondScore = -1;
    int bestNz = 0, bestLm = 0, bestMm = 0, bestExCd = 0, bestPed0 = 0, bestPrev = 0;

    auto evalBase = [&](const unsigned char* basePtr,
                        int* outNz, int* outLm, int* outMm,
                        int* outExCd, int* outPed0, int* outPrev) -> int {
        const unsigned char* eB = basePtr + static_cast<std::size_t>(iBom) * 20u;
        const unsigned char* eF = basePtr + static_cast<std::size_t>(iFtc) * 20u;
        const unsigned char* eR = basePtr + static_cast<std::size_t>(iRio) * 20u;
        std::uint32_t cdB = 0, cdF = 0, cdR = 0;
        std::memcpy(&cdB, eB + 12, 4);
        std::memcpy(&cdF, eF + 12, 4);
        std::memcpy(&cdR, eR + 12, 4);
        if (cdB == 0 || cdB >= 50000u || eB[7] >= 16u || eB[16] > 4u) return -1;
        if (cdF == 0 || cdF >= 50000u || eF[7] >= 16u || eF[16] > 4u) return -1;
        if (cdR == 0 || cdR >= 50000u || eR[7] >= 16u || eR[16] > 4u) return -1;
        if (eB[7] != eF[7] || eF[7] != eR[7]) return -1;
        unsigned char tImg = eB[7];

        int nonzero = 0, loadedMatch = 0, mismatch = 0;
        for (int k = 1; k < scanBlk; ++k)
        {
            const unsigned char* ek = basePtr + static_cast<std::size_t>(k) * 20u;
            std::uint32_t cdk = 0;
            std::memcpy(&cdk, ek + 12, 4);
            if (cdk > 0 && cdk < 50000u && ek[7] == tImg && ek[16] <= 4u) ++nonzero;
            if (blkStrideOk && blkLoaded[k] <= 1u)
            {
                bool infoLoaded = (ek[16] == 1);
                bool animLoaded = (blkLoaded[k] == 1);
                if (infoLoaded != animLoaded) ++mismatch;
                else if (animLoaded) ++loadedMatch;
            }
        }
        int minNonzero = (scanBlk > 4) ? ((scanBlk * 3) / 4) : 1;
        if (nonzero < minNonzero || mismatch > 2) return -1;

        int exactCd = ((cdB == 13u) ? 1 : 0) + ((cdF == 43u) ? 1 : 0) + ((cdR == 33u) ? 1 : 0);
        std::uint32_t cdPed = 0;
        if (iPed >= 0) std::memcpy(&cdPed, basePtr + static_cast<std::size_t>(iPed) * 20u + 12, 4);
        int pedCd0 = (iPed >= 0 && cdPed == 0) ? 1 : 0;

        const unsigned char* ePrev = basePtr - 20u;
        std::uint32_t cdPrev = 0;
        std::memcpy(&cdPrev, ePrev + 12, 4);
        int prevDiff = (cdPrev == 0 || ePrev[7] != tImg) ? 1 : 0;

        *outNz = nonzero;
        *outLm = loadedMatch;
        *outMm = mismatch;
        *outExCd = exactCd;
        *outPed0 = pedCd0;
        *outPrev = prevDiff;
        return exactCd * 1000 + loadedMatch * 25 + nonzero * 2 + pedCd0 * 20 + prevDiff * 15 - mismatch * 100;
    };

    if (infoBase != 0 && iBom >= 0 && iFtc >= 0 && iRio >= 0 &&
        iBom < scanBlk && iFtc < scanBlk && iRio < scanBlk)
    {
        constexpr int kScanStart = 25000;
        constexpr int kMaxScan   = 20000;
        constexpr int kChunk     = 256;
        constexpr int kWinCap    = 1024;
        static unsigned char win[kWinCap * 20u];

        int curWinId = kScanStart;
        int winLen = 0;
        bool eof = false;

        while (!eof && curWinId < kScanStart + kMaxScan)
        {
            while (winLen < kWinCap && curWinId + winLen < kScanStart + kMaxScan && !eof)
            {
                int toRead = kWinCap - winLen;
                if (toRead > kChunk) toRead = kChunk;
                int remainScan = (kScanStart + kMaxScan) - (curWinId + winLen);
                if (toRead > remainScan) toRead = remainScan;
                std::uintptr_t addr = infoBase + static_cast<std::uintptr_t>(curWinId + winLen) * 20u;
                unsigned char* dst = win + static_cast<std::size_t>(winLen) * 20u;
                if (bacaMemAman(addr, dst, static_cast<std::size_t>(toRead) * 20u))
                {
                    winLen += toRead;
                }
                else
                {
                    for (int s = 0; s < toRead; ++s)
                    {
                        if (!bacaMemAman(addr + static_cast<std::size_t>(s) * 20u,
                                         dst + static_cast<std::size_t>(s) * 20u, 20u))
                        {
                            eof = true;
                            break;
                        }
                        ++winLen;
                    }
                    if (!eof) eof = true;
                }
            }

            int maxOff = winLen - scanBlk;
            for (int off = 1; off <= maxOff; ++off)
            {
                int nz = 0, lm = 0, mm = 0, exCd = 0, ped0 = 0, prev = 0;
                int sc = evalBase(win + static_cast<std::size_t>(off) * 20u,
                                  &nz, &lm, &mm, &exCd, &ped0, &prev);
                if (sc >= 0)
                {
                    if (sc > bestScore)
                    {
                        secondScore = bestScore;
                        bestScore = sc;
                        bestBase = curWinId + off;
                        bestNz = nz;
                        bestLm = lm;
                        bestMm = mm;
                        bestExCd = exCd;
                        bestPed0 = ped0;
                        bestPrev = prev;
                    }
                    else if (sc > secondScore)
                    {
                        secondScore = sc;
                    }
                }
            }

            if (eof || curWinId + winLen >= kScanStart + kMaxScan) break;
            int keep = scanBlk;
            if (winLen <= keep) break;
            int drop = winLen - keep;
            std::memmove(win, win + static_cast<std::size_t>(drop) * 20u,
                         static_cast<std::size_t>(keep) * 20u);
            curWinId += drop;
            winLen = keep;
        }
    }

    char resBuf[256];
    std::snprintf(resBuf, sizeof(resBuf),
                  "IFP_BASE_RESOLVE src=%s info=0x%llX base=%d score=%d second=%d nz=%d/%d lm=%d mm=%d exCd=%d ped0=%d prev=%d",
              infoSrc, static_cast<unsigned long long>(infoBase),
                  bestBase, bestScore, secondScore,
                  bestNz, scanBlk - 1, bestLm, bestMm, bestExCd, bestPed0, bestPrev);
    tulisLogTombol(resBuf);

    int kIfpBaseId = -1;
    bool baseOk = (bestBase > 0) &&
                  ((bestExCd == 3 && bestMm <= 1) ||
                   (bestScore >= scanBlk && bestScore > secondScore));
    if (baseOk)
    {
        kIfpBaseId = bestBase;
    }
    else
    {
        tulisLogTombol("IFP_BASE_FAIL: tidak cukup yakin, skip RequestModel demi aman.");
        infoBase = 0;
    }

    constexpr int kReqFlags  = 0x02 | 0x08 | 0x10; // GAME_REQUIRED | KEEP_IN_MEMORY | PRIORITY

    const char* target[] = { "ped", "riot", "fight_c", "bomber" };
    constexpr int kJmlTarget = 4;
    bool perluLoad = false;

    for (int i = 0; i < kJmlTarget; ++i)
    {
        int idx = (fnGetBlkIdx != nullptr) ? fnGetBlkIdx(target[i]) : -1;
        void* blk = (fnGetBlk != nullptr) ? fnGetBlk(target[i]) : nullptr;
        unsigned char ld = 0;
        bool adaLoaded = (blk != nullptr && bacaMemAman(reinterpret_cast<std::uintptr_t>(blk) + 0x10, &ld, 1));

        if (adaLoaded && ld == 0 && idx >= 0 && (numBlk <= 0 || idx < numBlk) &&
            infoBase != 0 && fnReqModel != nullptr && fnLoadAll != nullptr)
        {
            unsigned char raw[20] = {};
            int modelId = kIfpBaseId + idx;
            std::uintptr_t entry = infoBase + static_cast<std::uintptr_t>(modelId) * 20u;
            if (bacaMemAman(entry, raw, sizeof(raw)))
            {
                std::uint32_t cdSize = 0;
                std::memcpy(&cdSize, raw + 12, 4);
                unsigned char imgId = raw[7];
                unsigned char state = raw[16];
                if (cdSize > 0 && cdSize < 50000u && imgId < 16u && state <= 4u)
                {
                    fnReqModel(modelId, kReqFlags);
                    perluLoad = true;
                    char rqBuf[128];
                    std::snprintf(rqBuf, sizeof(rqBuf),
                                  "STREAM_REQ [%s] modelId=%d cdSize=%u stateAwal=%u",
                                  target[i], modelId, static_cast<unsigned>(cdSize),
                                  static_cast<unsigned>(state));
                    tulisLogTombol(rqBuf);
                }
                else
                {
                    char hex[64] = {};
                    int pos = 0;
                    for (int b = 0; b < 20 && pos < static_cast<int>(sizeof(hex)) - 3; ++b)
                        pos += std::snprintf(hex + pos, sizeof(hex) - pos, "%02X", raw[b]);
                    char skBuf[224];
                    std::snprintf(skBuf, sizeof(skBuf),
                                  "STREAM_SKIP_ENTRY [%s] idx=%d modelId=%d cdSize=%u imgId=%u state=%u info20=%s",
                                  target[i], idx, modelId, static_cast<unsigned>(cdSize),
                                  static_cast<unsigned>(imgId), static_cast<unsigned>(state), hex);
                    tulisLogTombol(skBuf);
                }
            }
            else
            {
                char skBuf[128];
                std::snprintf(skBuf, sizeof(skBuf),
                              "STREAM_SKIP_READ [%s] modelId=%d entry=0x%llX",
                              target[i], modelId, static_cast<unsigned long long>(entry));
                tulisLogTombol(skBuf);
            }
        }
        else if (i > 0 && (!adaLoaded || ld == 0))
        {
            char skBuf[192];
            std::snprintf(skBuf, sizeof(skBuf),
                          "STREAM_SKIP_COND [%s] idx=%d adaLoaded=%d ld=%d numBlk=%d infoBase=0x%llX",
                          target[i], idx, adaLoaded ? 1 : 0, static_cast<int>(ld),
                          numBlk, static_cast<unsigned long long>(infoBase));
            tulisLogTombol(skBuf);
        }
    }


    if (perluLoad && fnLoadAll != nullptr)
    {
        fnLoadAll(true);
    }

    const char* candPed[] = {
        "JUMP_land", "FALL_land", "FALL_collapse", "FALL_front", "FALL_glide",
        "EV_dive", "EV_step", "Crouch_Roll_L", "Crouch_Roll_R", "WEAPON_crouch",
        "JUMP_glide", "run_stop", "run_stopR", "KO_skid_front"
    };
    const char* candRiot[] = {
        "RIOT_ANGRY", "RIOT_ANGRY_B", "RIOT_challenge", "RIOT_CHANT",
        "RIOT_PUNCHES", "RIOT_shout", "RIOT_FUKU"
    };
    const char* candFightC[] = {
        "FightC_G", "FightC_1", "FightC_2", "FightC_3",
        "FightC_block", "FightC_Spar", "FightC_Idle", "FightC_M"
    };
    const char* candBomber[] = {
        "BOM_Plant_Crouch_Out", "BOM_Plant_Crouch_In", "BOM_Plant_2Idle",
        "BOM_Plant", "BOM_Plant_In", "BOM_Plant_Loop"
    };

    const char** cands[kJmlTarget] = { candPed, candRiot, candFightC, candBomber };
    int candCounts[kJmlTarget] = {
        static_cast<int>(sizeof(candPed) / sizeof(candPed[0])),
        static_cast<int>(sizeof(candRiot) / sizeof(candRiot[0])),
        static_cast<int>(sizeof(candFightC) / sizeof(candFightC[0])),
        static_cast<int>(sizeof(candBomber) / sizeof(candBomber[0]))
    };

    for (int i = 0; i < kJmlTarget; ++i)
    {
        int idx = (fnGetBlkIdx != nullptr) ? fnGetBlkIdx(target[i]) : -1;
        void* blk = (fnGetBlk != nullptr) ? fnGetBlk(target[i]) : nullptr;
        unsigned char ld = 0;
        int bLoaded = (blk != nullptr && bacaMemAman(reinterpret_cast<std::uintptr_t>(blk) + 0x10, &ld, 1))
                          ? static_cast<int>(ld) : -1;
        int stateAkhir = -1;
        if (infoBase != 0 && idx >= 0)
        {
            unsigned char st = 0;
            std::uintptr_t entry = infoBase + static_cast<std::uintptr_t>(kIfpBaseId + idx) * 20u;
            if (bacaMemAman(entry + 16, &st, 1)) stateAkhir = static_cast<int>(st);
        }

        if (i > 0 && bLoaded == 1 && idx >= 0 && fnAddRef != nullptr)
        {
            fnAddRef(idx);
        }
        int refs = (fnGetRefs != nullptr && idx >= 0) ? fnGetRefs(idx) : -1;

        char stBuf[160];
        std::snprintf(stBuf, sizeof(stBuf),
                      "STREAM_LOAD [%s] idx=%d loaded=%d refs=%d state=%d",
                      target[i], idx, bLoaded, refs, stateAkhir);
        tulisLogTombol(stBuf);

        if (bLoaded == 1 && gFnGetAnimFromBlock != nullptr && blk != nullptr)
        {
            for (int c = 0; c < candCounts[i]; ++c)
            {
                void* hier = gFnGetAnimFromBlock(cands[i][c], blk);
                if (hier != nullptr)
                {
                    float dur = -1.0f;
                    unsigned char rawDur[4] = {};
                    if (bacaMemAman(reinterpret_cast<std::uintptr_t>(hier) + 0x18, rawDur, 4))
                        std::memcpy(&dur, rawDur, 4);
                    char cBuf[128];
                    std::snprintf(cBuf, sizeof(cBuf), "ANIM_CAND %s/%s dur=%.2fs",
                                  target[i], cands[i][c], dur);
                    tulisLogTombol(cBuf);
                }
            }
        }
    }
}

            
            static void Hook_CGameProcess()
{
    if (Orig_CGameProcess != nullptr)
    {
        Orig_CGameProcess();
    }

    if (!gGameLoopPernahJalan)
    {
        gGameLoopPernahJalan = true;
        tulisLogTombol("CGame::Process() berjalan! Siap memasang tombol...");
    }

        if (!gUmum.aktif || aml == nullptr || !gBisaPushUI) return;

            double sekarang = waktuSekarangDetik();

    if (gMintaShunshin.exchange(false) && (sekarang - gWaktuHitTombol[0] >= 0.06))
    {
        gWaktuHitTombol[0] = sekarang;
        jalankanShunshin();
    }
    if (gMintaShinra.exchange(false) && (sekarang - gWaktuHitTombol[1] >= 0.06))
    {
        gWaktuHitTombol[1] = sekarang;
        jalankanShinra();
    }
    if (gMintaKaton.exchange(false) && (sekarang - gWaktuHitTombol[2] >= 0.06))
    {
        gWaktuHitTombol[2] = sekarang;
        mulaiKaton(sekarang);
    }
    prosesRantaiKaton(sekarang);
    prosesGelombangShinra(sekarang);
    prosesHapusAsapShinra(sekarang);
    prosesStopAnimJutsu(sekarang);
    prosesProbeTouch(sekarang);
    probeBlokStreaming();
    

    

    if (!gTombolDibuat.load())
    {
        if (sekarang - gWaktuCobaBuat >= 1.0 && !gTaskSedangJalan.exchange(true))
        {
            gWaktuCobaBuat = sekarang;
            if (!aml->PushToJavaUIThread(buatTombolDiUI, nullptr))
            {
                gTaskSedangJalan.store(false);
                tulisLogTombol("GAGAL: PushToJavaUIThread(buatTombolDiUI) return false.");
            }
        }
    }
    else
    {
        // Cek ketukan tombol & update cooldown tiap 0.08 detik (ringan di CPU)
        if (sekarang - gWaktuPollTerakhir >= 0.03 && !gTaskSedangJalan.exchange(true))
        {
            gWaktuPollTerakhir = sekarang;
            if (!aml->PushToJavaUIThread(pollTombolDiUI, nullptr))
            {
                gTaskSedangJalan.store(false);
            }
        }
    }
}

// =======================================================
// 7. TITIK MULAI SAAT GAME DIBUKA
// =======================================================
template <typename TMemFn>
static bool ambilSlotVirtual(TMemFn fn, std::size_t* outSlot)
{
    struct PmfABI { std::uintptr_t ptr; std::ptrdiff_t adj; };
    if (sizeof(TMemFn) != sizeof(PmfABI)) return false;
    PmfABI pmf{};
    std::memcpy(&pmf, &fn, sizeof(pmf));
        if ((pmf.adj & 1) == 0) return false;
    if (outSlot != nullptr) *outSlot = static_cast<std::size_t>(pmf.ptr / sizeof(void*));

    return true;
}

static std::size_t hitungSlotVtableAML()
{
    if (aml == nullptr) return 0;
    std::uintptr_t* vtable = *reinterpret_cast<std::uintptr_t**>(aml);
    if (vtable == nullptr || vtable[0] == 0) return 0;

    Dl_info baseInfo{};
    if (dladdr(reinterpret_cast<void*>(vtable[0]), &baseInfo) == 0 || baseInfo.dli_fbase == nullptr)
        return 0;

    std::uintptr_t baseAddr = reinterpret_cast<std::uintptr_t>(baseInfo.dli_fbase);
    std::uintptr_t vtableAddr = reinterpret_cast<std::uintptr_t>(vtable);
    bool cekBatasAtas = (vtable[0] >= baseAddr && vtable[0] < vtableAddr);

    std::size_t count = 0;
    for (std::size_t i = 0; i < 250; ++i)
    {
        std::uintptr_t fnPtr = vtable[i];
        if (fnPtr < 0x10000u || (fnPtr >> 48) != 0 || (fnPtr & 3u) != 0) break;
        if (cekBatasAtas && (fnPtr < baseAddr || fnPtr >= vtableAddr)) break;

        Dl_info info{};
        if (dladdr(reinterpret_cast<void*>(fnPtr), &info) == 0 || info.dli_fbase != baseInfo.dli_fbase)
            break;
        ++count;
    }
    return count;
}

template <typename TMemFn>
static bool cekSatuSlot(const char* nama, std::size_t totalSlot, TMemFn fn)
{
    std::size_t slot = 0;
    bool ada = ambilSlotVirtual(fn, &slot);
    bool aman = (ada && slot < totalSlot);
    char buf[120];
    std::snprintf(buf, sizeof(buf), "VTABLE %-18s slot=%zu -> %s",
        nama, slot, aman ? "AMAN" : "TIDAK ADA DI AML 1.4");
    tulisLogTombol(buf);
    return aman;
}

static void cekSemuaSlotAML()
{
    using AmlCls = std::remove_pointer<decltype(aml)>::type;
    std::size_t total = hitungSlotVtableAML();
    char head[100];
    std::snprintf(head, sizeof(head), "Jumlah slot vtable libAML.so terdeteksi: %zu", total);
    tulisLogTombol(head);

    gBisaShowToast       = cekSatuSlot("ShowToast",          total, &AmlCls::ShowToast);
    gBisaGetJNIEnv       = cekSatuSlot("GetJNIEnvironment",  total, &AmlCls::GetJNIEnvironment);
    gBisaDoVibro         = cekSatuSlot("DoVibro(int)",       total, static_cast<void (AmlCls::*)(int)>(&AmlCls::DoVibro));
    gBisaPushUI          = cekSatuSlot("PushToJavaUIThread", total, &AmlCls::PushToJavaUIThread);
    gBisaDisplaySize     = cekSatuSlot("GetDisplaySize",     total, &AmlCls::GetDisplaySize);
    gBisaCurrentActivity = cekSatuSlot("GetCurrentActivity", total, &AmlCls::GetCurrentActivity);
    gBisaDisplayDPI      = cekSatuSlot("GetDisplayDPI",      total, &AmlCls::GetDisplayDPI);
    gBisaForeground      = cekSatuSlot("IsAppInForeground",  total, &AmlCls::IsAppInForeground);
}
extern "C" void OnModLoad()

{
    if (aml == nullptr) return;

    const char* rawPath = aml->GetConfigPath();
    if (rawPath == nullptr || rawPath[0] == '\0') return;

    std::string folderConfig(rawPath);
    if (folderConfig.back() != '/') folderConfig += '/';

    gPathIni = folderConfig + "JutsuPack.ini";
    std::string pathStatus = folderConfig + "JutsuPack_status.txt";
    gPathLogTombol = folderConfig + "JutsuPack_tombol_log.txt";

    tulisLogTombol("=== LOG TOMBOL JUTSU PACK v0.2 ===", true);
    muatConfig(gPathIni);
    tulisLogStatus(pathStatus);
        cekSemuaSlotAML();
    

    if (!gUmum.aktif)
    {
        tulisLogTombol("Mod nonaktif di JutsuPack.ini (Umum -> Aktif=0).");
        return;
    }

    // Pasang hook ke CGame::Process()
    void* handleGTASA = aml->GetLibHandle("libGTASA.so");
    if (handleGTASA == nullptr)
    {
        handleGTASA = dlopen("libGTASA.so", RTLD_NOLOAD);
    }

    if (handleGTASA == nullptr)
    {
        tulisLogTombol("GAGAL: handle libGTASA.so tidak ditemukan.");
        return;
    }
muatSimbolJurus(handleGTASA);

    uintptr_t addrProcess = aml->GetSym(handleGTASA, "_ZN5CGame7ProcessEv");
    if (addrProcess == 0)
    {
        addrProcess = reinterpret_cast<uintptr_t>(dlsym(handleGTASA, "_ZN5CGame7ProcessEv"));
    }

    if (addrProcess == 0)
    {
        tulisLogTombol("GAGAL: Simbol CGame::Process() tidak ditemukan.");
        return;
    }

    bool okHook = aml->Hook(
        reinterpret_cast<void*>(addrProcess),
        reinterpret_cast<void*>(Hook_CGameProcess),
        reinterpret_cast<void**>(&Orig_CGameProcess)
    );

    if (okHook && Orig_CGameProcess != nullptr)
    {
        tulisLogTombol("Hook CGame::Process() BERHASIL dipasang!");
    }
    else
    {
        tulisLogTombol("GAGAL memasang Hook CGame::Process().");
    }

    __android_log_print(ANDROID_LOG_INFO, "JutsuPack", "JutsuPack v0.2 dimuat.");
}
