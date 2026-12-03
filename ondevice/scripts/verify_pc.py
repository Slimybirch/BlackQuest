"""pc check of the staged toolchain: unpacks assets/toolchain.zip and runs the app's own compile and link lines
(Pipeline.java) with the ndk's windows clang/ld.lld in place of the arm64 ones, on the local generated/game (read
only, never packaged). every header used must come from the archive or the generated folder.
verify_pc.py [jobs] [--all]: one small and the largest partition, or --all of them"""
import os, re, shutil, subprocess, sys, time, zipfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(ROOT, 'out', 'ondevice')
NDKBIN = os.path.join(ROOT, 'toolchain', 'android-sdk', 'ndk', '28.2.13676358', 'toolchains', 'llvm', 'prebuilt',
                      'windows-x86_64', 'bin')
GEN = os.path.join(ROOT, 'generated', 'game')
V = os.path.join(OUT, 'verify')
TC = os.path.join(V, 'tc')
OBJ = os.path.join(V, 'obj')


def compile_args(src, o):
    # Pipeline.compileArgs, with the arm64 clang swapped for the ndk's
    sysroot, res = TC + '/sysroot', TC + '/clang/19'
    return [os.path.join(NDKBIN, 'clang++.exe'), '-no-canonical-prefixes', '--target=aarch64-none-linux-android29',
            '--sysroot=' + sysroot, '-resource-dir=' + res, '-I' + TC + '/compat', '-I' + TC + '/sdk/harness/compat',
            '-I' + TC + '/sdk/runtime', '-I' + GEN, '-DANDROID', '-fdata-sections', '-ffunction-sections',
            '-funwind-tables', '-fstack-protector-strong', '-D_FORTIFY_SOURCE=2', '-Wformat',
            '-Werror=format-security', '-O2', '-g', '-DNDEBUG', '-std=gnu++20', '-fPIC', '-fno-strict-aliasing',
            '-fsigned-char', '-pthread', '-O2', '-w', '-fno-strict-aliasing', '-fsigned-char',
            '-MD', '-MF', o + '.d', '-c', src, '-o', o]


def link_args(objs, so):
    # Pipeline.link
    sysroot, res = TC + '/sysroot', TC + '/clang/19'
    lib = sysroot + '/usr/lib/aarch64-linux-android'
    builtins = res + '/lib/linux/libclang_rt.builtins-aarch64-android.a'
    return ([os.path.join(NDKBIN, 'ld.lld.exe'), '--sysroot=' + sysroot, '-EL', '--fix-cortex-a53-843419', '-z', 'now',
             '-z', 'relro', '-z', 'max-page-size=16384', '--hash-style=gnu', '--eh-frame-hdr', '-m', 'aarch64linux',
             '-shared', '-o', so, lib + '/29/crtbegin_so.o', '-L' + res + '/lib/linux/aarch64', '-L' + lib + '/29',
             '-L' + lib, '--build-id=sha1', '--gc-sections'] + objs +
            ['-Bstatic', '-lc++', '-Bdynamic', '-lm', builtins, '-l:libunwind.a', '-ldl', '-lc', builtins,
             '-l:libunwind.a', '-ldl', lib + '/29/crtend_so.o'])


def main():
    jobs = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 8
    shutil.rmtree(V, ignore_errors=True)
    os.makedirs(OBJ)
    with zipfile.ZipFile(os.path.join(OUT, 'stage', 'assets', 'toolchain.zip')) as z:
        z.extractall(TC)
    parts = int(re.search(r'(?m)^partitions\s*=\s*(\d+)', open(os.path.join(TC, 'config', 'game.toml')).read())[1])
    srcs = [os.path.join(GEN, 'x86_func_mapping.cpp')] + [os.path.join(GEN, f'x86_recomp.{i}.cpp') for i in range(parts)]
    srcs.sort(key=os.path.getsize, reverse=True)
    if '--all' not in sys.argv:
        srcs = [srcs[0], srcs[-1]]

    def one(src):
        o = os.path.join(OBJ, os.path.basename(src) + '.o')
        t = time.time()
        r = subprocess.run(compile_args(src, o), capture_output=True, text=True)
        return src, r.returncode, time.time() - t, r.stderr

    t0 = time.time()
    bad = 0
    with ThreadPoolExecutor(jobs) as ex:
        for src, code, sec, err in ex.map(one, srcs):
            print(f'{os.path.basename(src):24} exit {code} {sec:6.1f} s')
            if code:
                bad += 1
                print(err[-3000:])
    print(f'compile: {len(srcs)} files, {time.time() - t0:.1f} s, {bad} failed')
    # every header must resolve inside the archive or the generated folder
    tc, gen = os.path.normcase(os.path.abspath(TC)), os.path.normcase(os.path.abspath(GEN))
    outside, headers = set(), set()
    for d in os.listdir(OBJ):
        if not d.endswith('.d'):
            continue
        # text mode makes \r\n a \n; a backslash at a line's end continues it
        text = open(os.path.join(OBJ, d)).read().replace('\\\n', ' ')
        for p in text.split('.o:', 1)[1].split() if '.o:' in text else []:
            p = os.path.normcase(os.path.abspath(p))
            headers.add(p)
            if not (p.startswith(tc) or p.startswith(gen)):
                outside.add(p)
    print(f'headers used: {len(headers)}, outside the archive/generated: {len(outside)}')
    for p in sorted(outside)[:20]:
        print('  OUTSIDE', p)
    if bad or outside:
        sys.exit(1)
    objs = sorted(os.path.join(OBJ, f) for f in os.listdir(OBJ) if f.endswith('.o'))
    so = os.path.join(V, 'libgame_test.so')
    r = subprocess.run(link_args(objs, so), capture_output=True, text=True)
    print(f'link: exit {r.returncode}, {os.path.getsize(so) >> 10 if os.path.exists(so) else 0} KB')
    print(r.stdout[-2000:], r.stderr[-2000:])
    sys.exit(r.returncode)


main()
