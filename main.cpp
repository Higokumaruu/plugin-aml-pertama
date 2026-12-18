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
};

static PengaturanUmum gUmum;
static PengaturanShunshin gShunshin;
static PengaturanShinra gShinra;
static PengaturanKaton gKaton;
static PengaturanTombol gTombol;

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
            else if (kunci == "Cooldown") gShunshin.cooldown = batasiFloat(static_cast<float>(std::atof(nilai.c_str())), 0.5f, 60.0f);
        }
        else if (bagianAktif == "ShinraTensei")
        {
            if (kunci == "Aktif") gShinra.aktif = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "Radius") gShinra.radius = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Kekuatan") gShinra.kekuatan = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Cooldown") gShinra.cooldown = batasiFloat(static_cast<float>(std::atof(nilai.c_str())), 0.5f, 60.0f);
        }
        else if (bagianAktif == "Katon")
        {
            if (kunci == "Aktif") gKaton.aktif = (std::atoi(nilai.c_str()) != 0);
            else if (kunci == "JumlahLedakan") gKaton.jumlahLedakan = std::atoi(nilai.c_str());
            else if (kunci == "JarakAntar") gKaton.jarakAntar = static_cast<float>(std::atof(nilai.c_str()));
            else if (kunci == "Cooldown") gKaton.cooldown = batasiFloat(static_cast<float>(std::atof(nilai.c_str())), 0.5f, 60.0f);
        }
        else if (bagianAktif == "Tombol")
        {
            if (kunci == "Ukuran") gTombol.ukuran = batasiInt(std::atoi(nilai.c_str()), 28, 120);
            else if (kunci == "Transparansi") gTombol.transparansi = batasiInt(std::atoi(nilai.c_str()), 20, 100);
            else if (kunci == "JarakTepiKanan") gTombol.jarakTepiKanan = batasiInt(std::atoi(nilai.c_str()), 0, 300);
            else if (kunci == "PosisiAtasPersen") gTombol.posisiAtasPersen = batasiInt(std::atoi(nilai.c_str()), 0, 85);
            else if (kunci == "JarakAntar") gTombol.jarakAntar = batasiInt(std::atoi(nilai.c_str()), 0, 40);
            else if (kunci == "Susunan") gTombol.susunanVertikal = (strcasecmp(nilai.c_str(), "Horizontal") != 0);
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

        char buf[180];
        std::snprintf(buf, sizeof(buf),
            "BERHASIL membuat %d tombol! Layar=%dx%d DPI=%d UkuranPx=%d AtasPx=%d KananPx=%d",
            jumlahTombolAktif, wLayar, hLayar, dpi, ukuranPx, marginAtasPx, marginKananPx);
        tulisLogTombol(buf);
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

static void pollTombolDiUI(void* /*data*/)
{
    LepasTaskGuard lepas;
    if (aml == nullptr || !gTombolDibuat.load()) return;

    JNIEnv* env = aml->GetJNIEnvironment();
    if (env == nullptr || !gMidIsChecked || !gMidSetChecked) return;

    double sekarang = waktuSekarangDetik();
    float cooldownJutsu[JUMLAH_JUTSU] = { gShunshin.cooldown, gShinra.cooldown, gKaton.cooldown };

    for (int i = 0; i < JUMLAH_JUTSU; ++i)
    {
        jobject btn = gBtnRef[i];
        if (btn == nullptr) continue;

        jboolean tertekan = env->CallBooleanMethod(btn, gMidIsChecked);
        if (cekErrorJNI(env, "isChecked")) continue;

        if (tertekan == JNI_TRUE)
        {
            env->CallVoidMethod(btn, gMidSetChecked, JNI_FALSE);
            cekErrorJNI(env, "setChecked(false)");

            if (sekarang >= gCooldownSampai[i])
            {
                gCooldownSampai[i] = sekarang + static_cast<double>(cooldownJutsu[i]);
                ++gJumlahKetuk[i];

                                if (gBisaDoVibro) aml->DoVibro(25);
                
                                if (gBisaShowToast) aml->ShowToast(false, "%s! (Tes Tombol #%d - CD %.1fs)",

                    gNamaJutsu[i], gJumlahKetuk[i], cooldownJutsu[i]);

                char buf[140];
                std::snprintf(buf, sizeof(buf), "TOMBOL DIKETUK: %s (total #%d, CD=%.1fs)",
                    gNamaJutsu[i], gJumlahKetuk[i], cooldownJutsu[i]);
                tulisLogTombol(buf);
            }
        }

        // Hitung & perbarui tampilan cooldown hanya saat angka detiknya berubah
        double sisa = gCooldownSampai[i] - sekarang;
        int detikTampil = (sisa > 0.0) ? static_cast<int>(std::ceil(sisa)) : 0;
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
        if (sekarang - gWaktuPollTerakhir >= 0.08 && !gTaskSedangJalan.exchange(true))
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
extern "C" void OnModLoad()
template <typename TMemFn>
static bool ambilSlotVirtual(TMemFn fn, std::size_t* outSlot)
{
    struct PmfABI { std::uintptr_t ptr; std::ptrdiff_t adj; };
    if (sizeof(TMemFn) != sizeof(PmfABI)) return false;
    PmfABI pmf{};
    std::memcpy(&pmf, &fn, sizeof(pmf));
    if ((pmf.ptr & 1u) == 0) return false;
    if (outSlot != nullptr) *outSlot = static_cast<std::size_t>((pmf.ptr - 1u) / sizeof(void*));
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

{
    if (aml == nullptr) return;

    const char* rawPath = aml->GetConfigPath();
    if (rawPath == nullptr || rawPath[0] == '\0') return;

    std::string folderConfig(rawPath);
    if (folderConfig.back() != '/') folderConfig += '/';

    std::string pathIni = folderConfig + "JutsuPack.ini";
    std::string pathStatus = folderConfig + "JutsuPack_status.txt";
    gPathLogTombol = folderConfig + "JutsuPack_tombol_log.txt";

    tulisLogTombol("=== LOG TOMBOL JUTSU PACK v0.2 ===", true);
    muatConfig(pathIni);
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
