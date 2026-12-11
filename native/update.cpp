// The options menu's update check: BlackActivity asks GitHub and shows the answer in a dialog of its own; on desktop
// the code below asks it and the panel's notice tells the player to run the Builder
#include <atomic>

#ifdef __ANDROID__
#include <jni.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

namespace host {

// a method of the activity; any thread, SDL attaches it to the VM. a missing method leaves an exception pending,
// which aborts the app at the next JNI call unless cleared
template <typename F>
static void WithActivity(const char* name, const char* sig, F&& call) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, name, sig);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (m) call(env, activity, m);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
}

void CheckForUpdates() {
    WithActivity("checkForUpdates", "()V", [](JNIEnv* env, jobject a, jmethodID m) { env->CallVoidMethod(a, m); });
}

// asked once, then kept here: the menu reads it every frame
static std::atomic<int> g_startup{-1};

bool StartupCheck() {
    int v = g_startup.load();
    if (v < 0) {
        v = 1;
        WithActivity("isStartupCheckEnabled", "()Z",
                     [&](JNIEnv* env, jobject a, jmethodID m) { v = env->CallBooleanMethod(a, m) ? 1 : 0; });
        g_startup = v;
    }
    return v != 0;
}

void SetStartupCheck(bool on) {
    g_startup = on ? 1 : 0;
    WithActivity("setStartupCheckEnabled", "(Z)V",
                 [&](JNIEnv* env, jobject a, jmethodID m) { env->CallVoidMethod(a, m, jboolean(on)); });
}

}  // namespace host
#else
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "app/app.h"
#include "build_info.h"
#include "core/log.h"

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#endif

namespace app {
void SetUpdateNotice(const std::string& text);
}

namespace host {

namespace {

// the latest release's tag through the system's curl (windows 10+ and steamos ship it): no http library to link
std::string LatestTag() {
    FILE* p = popen("curl -s -m 10 -H \"Accept: application/vnd.github+json\" "
                    "https://api.github.com/repos/Slimybirch/BlackXR/releases/latest", "r");
    if (!p) return {};
    std::string body;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof(buf), p)) > 0;) body.append(buf, n);
    pclose(p);
    size_t k = body.find("\"tag_name\"");
    if (k == std::string::npos) return {};
    size_t a = body.find('"', body.find(':', k) + 1), b = a == std::string::npos ? a : body.find('"', a + 1);
    return b == std::string::npos ? std::string() : body.substr(a + 1, b - a - 1);
}

// "v0.6.4" against "0.6.3": number by number
bool Newer(const std::string& tag, const std::string& mine) {
    auto parts = [](const std::string& v) {
        std::vector<int> out;
        int n = -1;
        for (char c : v) {
            if (c >= '0' && c <= '9') n = (n < 0 ? 0 : n * 10) + (c - '0');
            else if (n >= 0) out.push_back(n), n = -1;
        }
        if (n >= 0) out.push_back(n);
        return out;
    };
    return parts(tag) > parts(mine);
}

// the player's choice kept beside the settings: the file's presence turns the startup check off
std::filesystem::path OffFile() { return app::ExeDir() / "no_update_check"; }

}  // namespace

void CheckForUpdates() {
    std::thread([] {
        std::string tag = LatestTag();
        if (tag.empty()) {
            LOGW("update: no answer from github");
            return;
        }
        LOGR("Update: latest %s, this build %s", tag.c_str(), BLACK_VERSION);
        if (!Newer(tag, BLACK_VERSION)) return;
        // pcvr updates through the Builder (it rebuilds the game from the player's disc); the steam frame's launcher
        // fetches and rebuilds on its own
        app::SetUpdateNotice("Black XR " + tag + " is out: " + std::string(BLACK_UPDATE_HOW));
    }).detach();
}

static std::atomic<int> g_startup{-1};

bool StartupCheck() {
    int v = g_startup.load();
    if (v < 0) {
        std::error_code ec;
        v = std::filesystem::exists(OffFile(), ec) ? 0 : 1;
        g_startup = v;
    }
    return v != 0;
}

void SetStartupCheck(bool on) {
    g_startup = on ? 1 : 0;
    std::error_code ec;
    if (on) std::filesystem::remove(OffFile(), ec);
    else std::ofstream(OffFile()) << "off\n";
}

}  // namespace host
#endif
