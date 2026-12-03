"""stages what the apk carries into out/ondevice/stage: the arm64 tools as jniLibs (lib<name>.so, so android
extracts them where they may be executed) and assets/toolchain.zip (ndk sysroot, clang's resource dir, the sdk's
runtime headers and xdk folder, config/game.toml). never game data: the xbe is found on the device at run time"""
import hashlib, os, shutil, sys, zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(ROOT, 'out', 'ondevice')
NDK = os.path.join(ROOT, 'toolchain', 'android-sdk', 'ndk', '28.2.13676358', 'toolchains', 'llvm', 'prebuilt',
                   'windows-x86_64')
SDK = os.path.join(ROOT, 'ref', 'XboxXBE-Recomp')
LLVM = os.path.join(OUT, 'llvm-android')
STAGE = os.path.join(OUT, 'stage')
OTHER_ARCHES = {'arm-linux-androideabi', 'i686-linux-android', 'x86_64-linux-android', 'riscv64-linux-android'}
FORBIDDEN = ('.xbe', '.iso', '.xiso')


def first(*paths):
    for p in paths:
        if os.path.isfile(p):
            return p
    sys.exit('missing: ' + ' or '.join(paths))


def tree(src, dst, skip_dirs=()):
    for d, dirs, files in os.walk(src):
        dirs[:] = [x for x in dirs if x not in skip_dirs]
        for f in files:
            p = os.path.join(d, f)
            yield p, dst + '/' + os.path.relpath(p, src).replace(os.sep, '/')


def main():
    shutil.rmtree(STAGE, ignore_errors=True)
    libs = os.path.join(STAGE, 'jniLibs', 'arm64-v8a')
    os.makedirs(libs)
    tools = {
        'libclang.so': first(os.path.join(LLVM, 'bin', 'clang-19'), os.path.join(LLVM, 'bin', 'clang')),
        'liblld.so': first(os.path.join(LLVM, 'bin', 'lld')),
        'libxbe_recomp.so': first(os.path.join(OUT, 'recomp-android', 'xbe_recomp')),
    }
    for name, src in tools.items():
        with open(src, 'rb') as f:
            head = f.read(20)
        # elf, 64-bit, little endian, e_machine 183 (aarch64)
        if head[:4] != b'\x7fELF' or head[4] != 2 or head[18] != 183:
            sys.exit(src + ' is not an aarch64 elf')
        shutil.copyfile(src, os.path.join(libs, name))
        print(f'{name:20} {os.path.getsize(src) >> 20:4} MB  <- {src}')

    files = []
    sysroot = os.path.join(NDK, 'sysroot')
    files += tree(os.path.join(sysroot, 'usr', 'include'), 'sysroot/usr/include', OTHER_ARCHES)
    lib = os.path.join(sysroot, 'usr', 'lib', 'aarch64-linux-android')
    files += tree(os.path.join(lib, '29'), 'sysroot/usr/lib/aarch64-linux-android/29')
    for a in ('libc++_static.a', 'libc++abi.a'):
        files.append((os.path.join(lib, a), 'sysroot/usr/lib/aarch64-linux-android/' + a))
    # clang's own builtin headers (arm_neon.h, stddef.h...) from the clang built, the runtime libraries from the ndk
    res_inc = os.path.join(LLVM, 'lib', 'clang', '19', 'include')
    if not os.path.isfile(os.path.join(res_inc, 'stddef.h')):
        sys.exit('no resource headers in ' + res_inc)
    files += tree(res_inc, 'clang/19/include')
    ndk_rt = os.path.join(NDK, 'lib', 'clang', '19', 'lib', 'linux')
    files.append((os.path.join(ndk_rt, 'libclang_rt.builtins-aarch64-android.a'),
                  'clang/19/lib/linux/libclang_rt.builtins-aarch64-android.a'))
    files.append((os.path.join(ndk_rt, 'aarch64', 'libunwind.a'), 'clang/19/lib/linux/aarch64/libunwind.a'))
    files += tree(os.path.join(SDK, 'runtime'), 'sdk/runtime')
    files += tree(os.path.join(SDK, 'harness', 'compat'), 'sdk/harness/compat')
    files += tree(os.path.join(SDK, 'xdk'), 'sdk/xdk')
    for f in ('LICENSE', 'THIRD_PARTY.txt', 'SDK_VERSION'):
        files.append((os.path.join(SDK, f), 'sdk/' + f))
    files += tree(os.path.join(ROOT, 'native', 'compat'), 'compat')
    files.append((os.path.join(ROOT, 'config', 'game.toml'), 'config/game.toml'))

    for src, name in files:
        low = name.lower()
        if low.endswith(FORBIDDEN) or 'generated/' in low or name.startswith('assets/'):
            sys.exit('refusing to package ' + name)

    assets = os.path.join(STAGE, 'assets')
    os.makedirs(assets)
    zpath = os.path.join(assets, 'toolchain.zip')
    raw = 0
    with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for src, name in sorted(files, key=lambda x: x[1]):
            # fixed times: the same inputs make the same archive, and so the same version below
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            with open(src, 'rb') as f:
                data = f.read()
            raw += len(data)
            z.writestr(info, data)
    h = hashlib.sha256(open(zpath, 'rb').read()).hexdigest()[:16]
    with open(os.path.join(assets, 'toolchain.ver'), 'w') as f:
        f.write(h + '\n')
    print(f'toolchain.zip: {len(files)} files, {raw >> 20} MB -> {os.path.getsize(zpath) >> 20} MB, version {h}')


main()
