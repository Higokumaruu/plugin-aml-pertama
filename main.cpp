#include <mod/amlmod.h>
#include <android/log.h>
#include <cstdio>
#include <string>

MYMOD(net.higokumaruu.pluginpertama, Plugin Pertama, 1.0, Higokumaruu)
NEEDGAME(com.rockstargames.gtasa)

extern "C" void OnModLoad()
{
    __android_log_print(
        ANDROID_LOG_INFO,
        "PluginPertama",
        "Halo! Plugin AML pertama berhasil dimuat di GTA SA v2.10 64-bit!"
    );

    if (aml == nullptr) return;

    const char* rawPath = aml->GetConfigPath();
    if (rawPath == nullptr || rawPath[0] == '\0') return;

    std::string folderConfig(rawPath);
    if (folderConfig.back() != '/')
    {
        folderConfig += '/';
    }

    std::string fileBukti = folderConfig + "bukti_plugin_pertama.txt";
    FILE* f = std::fopen(fileBukti.c_str(), "w");
    if (f != nullptr)
    {
        std::fprintf(f, "BERHASIL!\n");
        std::fprintf(f, "Plugin Pertama buatan Higokumaruu aktif di GTA SA v2.10 64-bit!\n");
        std::fclose(f);
    }
}
