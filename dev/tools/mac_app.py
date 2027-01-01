# 맥의 앱을 묶는다. 게임에서 뽑은 표는 GitHub 에 올리지 않으므로 둘로 나뉜다
#   python3 dev/tools/mac_app.py make <본체들이 있는 폴더> <나올 폴더>      맥에서: 표 없이 묶고 서명한다. 폴더에 mac-client-<버전> 과 라이브러리
#   python dev/tools/mac_app.py fill <앱.zip> <Equilient.exe> <나올.zip>  아무 데서나: 나눠 주는 exe 에 담긴 표를 넣고, 서명에 적힌 그 파일의 해시만 맞춘다
import hashlib, io, pathlib, plistlib, re, struct, subprocess, sys, time, zipfile
root = pathlib.Path(__file__).resolve().parents[2]
NAME, VERSION = (re.search(rf'{k} "(.+?)"', (root / 'src/app_name.h').read_text(encoding='utf-8'))[1] for k in ('APP_NAME', 'APP_VERSION'))
versions = re.findall(r'"([\d.]+)"', re.search(r'kVersions\[\]\{(.*?)\}', (root / 'src/version.h').read_text(encoding='utf-8'))[1])
MAIN, SEAL, BUNDLE = f'{NAME}.app/Contents/MacOS/{NAME}', f'{NAME}.app/Contents/_CodeSignature/CodeResources', f'{NAME}.app/Contents/Resources/bundle.zip'

def icns(ico):  # 가장 큰 그림(256, PNG) 하나
    count = struct.unpack_from('<H', ico, 4)[0]; size, at = max(struct.unpack_from('<II', ico, 6 + 16 * i + 8) for i in range(count) if ico[6 + 16 * i] == 0)
    png = ico[at:at + size]; assert png[:4] == b'\x89PNG'
    return b'icns' + struct.pack('>I', 16 + size) + b'ic08' + struct.pack('>I', 8 + size) + png

def pack(files, out):  # {이름: (내용, 실행하나)}
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, (data, runs) in files.items():
            i = zipfile.ZipInfo(name, (2027, 1, 1, 0, 0, 0)); i.create_system = 3; i.external_attr = (0o100755 if runs else 0o100644) << 16; z.writestr(i, data, zipfile.ZIP_DEFLATED, 9)

def make(parts, to):
    app = to / f'{NAME}.app/Contents'; run = lambda *a: subprocess.run(list(map(str, a)), check=True)
    for d in ('MacOS', 'Frameworks', 'Resources'): (app / d).mkdir(parents=True)
    for v in versions: (app / 'MacOS' / (NAME if v == versions[0] else f'{NAME}-{v}')).write_bytes((parts / f'mac-client-{v}').read_bytes())
    assert len(list(parts.glob('*.dylib'))) == 5, '라이브러리가 모자람'
    for l in parts.glob('*.dylib'): (app / 'Frameworks' / l.name).write_bytes(l.read_bytes())
    (app / 'Resources/bundle.zip').write_bytes(b'empty'); (app / 'Resources/app.icns').write_bytes(icns((root / 'src/app/client.ico').read_bytes()))
    (app / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleName': NAME, 'CFBundleDisplayName': NAME, 'CFBundleExecutable': NAME, 'CFBundleIdentifier': 'io.github.eiqq.equilient', 'CFBundleIconFile': 'app', 'CFBundlePackageType': 'APPL', 'CFBundleInfoDictionaryVersion': '6.0',
        'CFBundleShortVersionString': VERSION, 'CFBundleVersion': VERSION, 'LSMinimumSystemVersion': '13.3', 'LSApplicationCategoryType': 'public.app-category.games', 'NSHighResolutionCapable': True, 'NSSupportsAutomaticGraphicsSwitching': True}))
    for f in [*(app / 'Frameworks').iterdir(), *(app / 'MacOS').iterdir()]: f.chmod(0o755)
    for f in [*(app / 'Frameworks').iterdir(), *(app / 'MacOS').iterdir()]:
        if f.name != NAME: run('codesign', '-f', '-s', '-', f)
    run('codesign', '-f', '-s', '-', app.parent); run('codesign', '--verify', '--deep', '--strict', app.parent)
    pack({f.relative_to(to).as_posix(): (f.read_bytes(), f.parent.name in ('MacOS', 'Frameworks')) for f in sorted(app.rglob('*')) if f.is_file()}, to / 'app.zip')

def fill(app, exe, out):
    z = zipfile.ZipFile(app); files = {i.filename: (z.read(i), bool(i.external_attr >> 16 & 0o100)) for i in z.infolist()}
    made = io.BytesIO(); have = zipfile.ZipFile(exe); names = [n for n in have.namelist() if not n.endswith(('.exe', '.dll'))]
    for need in ('bundle.txt', *(f'data/{v}/{n}' for v in versions for n in ('version.tsv', 'detail_spawn_ids.tsv'))): assert need in names, need
    with zipfile.ZipFile(made, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as b:
        for n in names: b.writestr(zipfile.ZipInfo(n, (2026, 1, 1, 0, 0, 0)), have.read(n), zipfile.ZIP_DEFLATED, 9)
        b.writestr(zipfile.ZipInfo('built.txt', (2026, 1, 1, 0, 0, 0)), str(int(time.time())))  # 새 판이 나왔는지 이것으로 견준다 (mac_patch.py 의 update.cpp)
    data = made.getvalue(); seal = files[SEAL][0]; listed = plistlib.loads(seal)
    was = listed['files']['Resources/bundle.zip']; old = hashlib.sha1(files[BUNDLE][0]).digest(); assert was == old, '서명에 적힌 것이 다른 모양임'
    listed['files']['Resources/bundle.zip'] = hashlib.sha1(data).digest()
    for k, h in (('hash', hashlib.sha1), ('hash2', hashlib.sha256)):
        if k in listed['files2']['Resources/bundle.zip']: listed['files2']['Resources/bundle.zip'][k] = h(data).digest()
    sealed, body = plistlib.dumps(listed), files[MAIN][0]; a, b = hashlib.sha256(seal).digest(), hashlib.sha256(sealed).digest(); assert body.count(a) == 1, '본체의 서명에 해시가 하나가 아님'
    body = body.replace(a, b).replace(hashlib.sha1(seal).digest(), hashlib.sha1(sealed).digest())  # 개발자 인증서가 없는 서명(ad-hoc)이라 해시만 맞으면 된다
    files.update({BUNDLE: (data, False), SEAL: (sealed, False), MAIN: (body, True)}); pack(files, out)
    print(out, f'{out.stat().st_size / 1e6:.1f} MB', hashlib.sha256(out.read_bytes()).hexdigest())

if __name__ == '__main__': {'make': make, 'fill': fill}[sys.argv[1]](*map(pathlib.Path, sys.argv[2:]))
