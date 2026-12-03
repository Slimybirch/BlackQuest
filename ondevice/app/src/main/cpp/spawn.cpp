#include <jni.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>
#include <vector>

extern char** environ;

// posix_spawn, not fork: the jvm is multithreaded and the child execs at once anyway
extern "C" JNIEXPORT jint JNICALL Java_com_slimybirch_blackquest_compiletest_Spawn_start(JNIEnv* env, jclass,
                                                                                         jobjectArray argv,
                                                                                         jstring output) {
    std::vector<std::string> args;
    for (jsize i = 0, n = env->GetArrayLength(argv); i < n; i++) {
        auto s = static_cast<jstring>(env->GetObjectArrayElement(argv, i));
        const char* c = env->GetStringUTFChars(s, nullptr);
        args.emplace_back(c);
        env->ReleaseStringUTFChars(s, c);
        env->DeleteLocalRef(s);
    }
    std::vector<char*> cargs;
    for (auto& a : args) cargs.push_back(a.data());
    cargs.push_back(nullptr);
    const char* out = env->GetStringUTFChars(output, nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    // stdout and stderr both to the step's own log file
    posix_spawn_file_actions_addopen(&fa, 1, out, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    pid_t pid = -1;
    int err = posix_spawn(&pid, cargs[0], &fa, nullptr, cargs.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    env->ReleaseStringUTFChars(output, out);
    return err ? -err : pid;
}

// {exit code (128 + signal when killed), max rss kb, user ms, system ms}
extern "C" JNIEXPORT jlongArray JNICALL Java_com_slimybirch_blackquest_compiletest_Spawn_await(JNIEnv* env, jclass,
                                                                                               jint pid) {
    int status = 0;
    rusage ru{};
    pid_t r;
    do r = wait4(pid, &status, 0, &ru);
    while (r < 0 && errno == EINTR);
    jlong res[4];
    if (r < 0) res[0] = -1;
    else if (WIFEXITED(status)) res[0] = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) res[0] = 128 + WTERMSIG(status);
    else res[0] = -1;
    res[1] = ru.ru_maxrss;
    res[2] = jlong(ru.ru_utime.tv_sec) * 1000 + ru.ru_utime.tv_usec / 1000;
    res[3] = jlong(ru.ru_stime.tv_sec) * 1000 + ru.ru_stime.tv_usec / 1000;
    jlongArray a = env->NewLongArray(4);
    env->SetLongArrayRegion(a, 0, 4, res);
    return a;
}

extern "C" JNIEXPORT void JNICALL Java_com_slimybirch_blackquest_compiletest_Spawn_kill(JNIEnv*, jclass, jint pid) {
    if (pid > 0) kill(pid, SIGKILL);
}

// a symlink in the app's data dir to an executable in nativeLibraryDir: whether exec through it works is one of
// the things this test reports
extern "C" JNIEXPORT jint JNICALL Java_com_slimybirch_blackquest_compiletest_Spawn_symlink(JNIEnv* env, jclass,
                                                                                           jstring target,
                                                                                           jstring link) {
    const char* t = env->GetStringUTFChars(target, nullptr);
    const char* l = env->GetStringUTFChars(link, nullptr);
    unlink(l);
    int r = symlink(t, l) ? -errno : 0;
    env->ReleaseStringUTFChars(target, t);
    env->ReleaseStringUTFChars(link, l);
    return r;
}
