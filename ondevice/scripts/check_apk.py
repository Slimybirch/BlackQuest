"""what an apk carries, and a refusal when anything of the game is in it: an xbe or disc image, recompiled code
(x86_recomp, func_mapping, or a libmain.so holding X86FuncMappings), textures (.ktx2/.dds) or dumps; looks inside
the nested toolchain.zip too. check_apk.py <apk>"""
import io, sys, zipfile

BAD_EXT = ('.xbe', '.iso', '.xiso', '.ktx2', '.dds', '.png.dump')
BAD_NAME = ('x86_recomp', 'func_mapping', 'generated/', 'textures_hd', 'dump')


def scan(z, where, bad):
    for i in z.infolist():
        n = i.filename.lower()
        if n.endswith(BAD_EXT) or any(b in n for b in BAD_NAME):
            bad.append(where + i.filename)
        if n.endswith('.so') or n.endswith('.a'):
            data = z.read(i)
            # the recompiled game's tables: only a libmain.so built from generated/ has them defined
            if b'X86FuncMappings' in data and b'sub_00011000' in data:
                bad.append(where + i.filename + ' (holds recompiled code)')
        if n.endswith('.zip'):
            scan(zipfile.ZipFile(io.BytesIO(z.read(i))), where + i.filename + '!', bad)


apk = zipfile.ZipFile(sys.argv[1])
total = 0
for i in apk.infolist():
    total += i.compress_size
    if i.file_size > 256 << 10:
        print(f'{i.file_size >> 10:8} KB ({i.compress_size >> 10:7} KB packed)  {i.filename}')
bad = []
scan(apk, '', bad)
print('game data found:', bad if bad else 'none')
sys.exit(1 if bad else 0)
