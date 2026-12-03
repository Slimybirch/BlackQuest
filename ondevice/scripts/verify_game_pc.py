"""pc check of the on-device game build: unpacks stage-game's toolchain.zip and runs GameBuilder.java's compile and
link lines (the arm64 clang/lld swapped for the ndk's windows ones) on a local generated/game (read only, never
packaged), linking libmain.so against the host kit and the apk's own SDL3, openxr loader and libc++_shared, with
--no-undefined as on the headset. Then lists what libmain.so needs and leaves undefined.
verify_game_pc.py <generated/game> <dir with libSDL3.so, libopenxr_loader.so, libc++_shared.so> [jobs]"""
import os, re, shutil, subprocess, sys, time, zipfile
from concurrent.futures import ThreadPoolExecutor

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
ROOT = os.environ.get('BLACKQUEST_ROOT', 'S:/BlackQuest')
OUT = os.path.join(ROOT, 'out', 'ondevice')
NDKBIN = os.path.join(ROOT, 'toolchain', 'android-sdk', 'ndk', '28.2.13676358', 'toolchains', 'llvm', 'prebuilt',
                      'windows-x86_64', 'bin')
V = os.path.join(OUT, 'verify-game')
TC = os.path.join(V, 'tc')
OBJ = os.path.join(V, 'obj')


def compile_args(gen, src, o):
    # GameBuilder.compileArgs
    return [os.path.join(NDKBIN, 'clang++.exe'), '-no-canonical-prefixes', '--target=aarch64-none-linux-android29',
            '--sysroot=' + TC + '/sysroot', '-resource-dir=' + TC + '/clang/19', '-I' + TC + '/compat',
            '-I' + TC + '/sdk/harness/compat', '-I' + TC + '/sdk/runtime', '-I' + gen, '-DANDROID', '-fdata-sections',
            '-ffunction-sections', '-funwind-tables', '-fstack-protector-strong', '-D_FORTIFY_SOURCE=2', '-Wformat',
            '-Werror=format-security', '-O2', '-DNDEBUG', '-std=gnu++20', '-fPIC', '-fno-strict-aliasing',
            '-fsigned-char', '-pthread', '-O2', '-w', '-fno-strict-aliasing', '-fsigned-char', '-c', src, '-o', o]


def link_args(so, objs, libdir):
    # GameBuilder.linkArgs
    sys_, res, kit = TC + '/sysroot', TC + '/clang/19', TC + '/hostkit'
    lib = sys_ + '/usr/lib/aarch64-linux-android'
    builtins = res + '/lib/linux/libclang_rt.builtins-aarch64-android.a'
    return ([os.path.join(NDKBIN, 'ld.lld.exe'), '--sysroot=' + sys_, '-EL', '--fix-cortex-a53-843419', '-z', 'now',
             '-z', 'relro', '-z', 'max-page-size=16384', '--hash-style=gnu', '--eh-frame-hdr', '-m', 'aarch64linux',
             '-shared', '-o', so, lib + '/29/crtbegin_so.o', '-L' + res + '/lib/linux/aarch64', '-L' + lib + '/29',
             '-L' + lib, '-L' + libdir, '-soname', 'libmain.so', '--build-id=sha1', '--no-rosegment',
             '--no-undefined-version', '--fatal-warnings', '--no-undefined', '--gc-sections', '-z',
             'max-page-size=16384'] + objs +
            ['--whole-archive', kit + '/libblackhost.a', '--no-whole-archive', libdir + '/libSDL3.so',
             kit + '/libglslang.a', kit + '/libglslang-default-resource-limits.a', '-lvulkan', '-landroid', '-llog',
             '-lz', libdir + '/libopenxr_loader.so', '-latomic', '-lm', '-lc++', '-lm', builtins, '-l:libunwind.a',
             '-ldl', '-lc', builtins, '-l:libunwind.a', '-ldl', lib + '/29/crtend_so.o'])


def main():
    gen, libdir = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    jobs = int(sys.argv[3]) if len(sys.argv) > 3 else 12
    shutil.rmtree(V, ignore_errors=True)
    os.makedirs(OBJ)
    with zipfile.ZipFile(os.path.join(OUT, 'stage-game', 'assets', 'toolchain.zip')) as z:
        z.extractall(TC)
    # as GameBuilder: the recompile's image_symbols.h must be the host's
    norm = lambda p: open(p, 'rb').read().replace(b'\r\n', b'\n')
    if norm(os.path.join(gen, 'image_symbols.h')) != norm(os.path.join(TC, 'hostkit', 'image_symbols.h')):
        sys.exit('image_symbols.h differs from the host kit\'s')
    parts = int(re.search(r'(?m)^partitions\s*=\s*(\d+)', open(os.path.join(TC, 'config', 'game.toml')).read())[1])
    srcs = [os.path.join(gen, 'x86_func_mapping.cpp')] + [os.path.join(gen, f'x86_recomp.{i}.cpp') for i in range(parts)]
    srcs.sort(key=os.path.getsize, reverse=True)

    def one(src):
        o = os.path.join(OBJ, os.path.basename(src) + '.o')
        r = subprocess.run(compile_args(gen, src, o), capture_output=True, text=True)
        return src, r.returncode, r.stderr

    t0 = time.time()
    with ThreadPoolExecutor(jobs) as ex:
        bad = [(s, e) for s, c, e in ex.map(one, srcs) if c]
    print(f'compile: {len(srcs)} files, {time.time() - t0:.1f} s, {len(bad)} failed')
    for s, e in bad[:3]:
        print(s, e[-2000:])
    if bad:
        sys.exit(1)
    objs = sorted(os.path.join(OBJ, f) for f in os.listdir(OBJ) if f.endswith('.o'))
    so = os.path.join(V, 'libmain.so')
    t0 = time.time()
    r = subprocess.run(link_args(so, objs, libdir), capture_output=True, text=True)
    print(f'link: exit {r.returncode}, {time.time() - t0:.1f} s, {os.path.getsize(so) >> 10 if os.path.exists(so) else 0} KB')
    print((r.stdout + r.stderr)[-4000:])
    if r.returncode:
        sys.exit(1)
    readelf = os.path.join(NDKBIN, 'llvm-readelf.exe')
    needed = re.findall(r'\(NEEDED\).*\[(.*)\]', subprocess.run([readelf, '-d', so], capture_output=True, text=True).stdout)
    print('NEEDED:', ' '.join(needed))
    nm = os.path.join(NDKBIN, 'llvm-nm.exe')
    und = subprocess.run([nm, '-D', '--undefined-only', so], capture_output=True, text=True).stdout.split('\n')
    und = [l.split()[-1] for l in und if l.strip()]
    # every undefined name must be defined by one of the libraries it needs (the apk's or the system's stubs)
    defined = set()
    paths = {n: os.path.join(libdir, n) for n in ('libSDL3.so', 'libopenxr_loader.so', 'libc++_shared.so')}
    stub = TC + '/sysroot/usr/lib/aarch64-linux-android/29'
    for n in needed:
        p = paths.get(n) or os.path.join(stub, n)
        out = subprocess.run([nm, '-D', '--defined-only', p], capture_output=True, text=True).stdout
        defined |= {l.split()[-1].split('@')[0] for l in out.split('\n') if l.strip()}
    missing = [u for u in und if u.split('@')[0] not in defined]
    print(f'undefined in libmain.so: {len(und)}, not defined by its NEEDED libraries: {len(missing)}')
    for m in missing[:30]:
        print('  MISSING', m)
    sys.exit(1 if missing else 0)


main()
