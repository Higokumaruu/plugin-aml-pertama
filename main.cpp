#include <mod/amlmod.h>
#include <android/log.h>

MYMOD(net.higokumaruu.pluginpertama, Plugin Pertama, 1.0, Higokumaruu)
NEEDGAME(com.rockstargames.gtasa)

extern "C" void OnModLoad()
{
    __android_log_print(
        ANDROID_LOG_INFO,
        "PluginPertama",
        "Halo! Plugin AML pertama berhasil dimuat di GTA SA v2.10 64-bit!"
    );
}
