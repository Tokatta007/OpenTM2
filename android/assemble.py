"""Assemble an unsigned APK (on Windows, Linux, or macOS) with Python 3.10+ and the Android SDK."""
import os, subprocess, tempfile, zipfile, hashlib, json, sys
from pathlib import Path
base=Path(__file__).resolve().parent
arm=Path(sys.argv[1]).resolve()
out=arm/'OpenTM2-arm64-unsigned.apk'
os.chdir(base)
sdkroot=Path(os.environ['ANDROID_SDK_ROOT'])
sdk=sdkroot/'build-tools/35.0.0'
android=sdkroot/'platforms/android-35/android.jar'
jdk=Path(os.environ['JAVA_HOME'])/'bin'
windows=os.name=='nt'
exe='.exe' if windows else ''
host='windows-x86_64' if windows else 'darwin-x86_64' if sys.platform=='darwin' else 'linux-x86_64'
strip=Path(os.environ['ANDROID_NDK_HOME'])/('toolchains/llvm/prebuilt/'+host+'/bin/llvm-strip'+exe)
src=base.parent
sdl=src/'third_party/psyz/external/SDL'

def run(*args):
    subprocess.run(list(map(str,args)),check=True)

def java(tool,*args):
    assert tool=='d8'
    run(jdk/('java'+exe),'-cp',sdk/'lib/d8.jar','com.android.tools.r8.D8',*args)

with tempfile.TemporaryDirectory(dir=base,prefix='apk-temp-') as temp:
    t=Path(temp)
    classes=t/'classes'
    classes.mkdir()
    sources=sorted((sdl/'android-project/app/src/main/java/org/libsdl/app').glob('*.java'))
    # The game has large local data structures. Request a full native stack for
    # the thread SDL creates here, without altering SDL's pristine submodule.
    activity=next(f for f in sources if f.name=='SDLActivity.java')
    sources.remove(activity)
    text=activity.read_text(encoding='utf8')
    old='new Thread(new SDLMain(), "SDLThread")'
    assert text.count(old)==1
    replacement=t/'SDLActivity.java'
    replacement.write_text(text.replace(old,'new Thread(null, new SDLMain(), "SDLThread", 16L << 20)'),encoding='utf8')
    run(jdk/('javac'+exe),'-encoding','UTF-8','-source','8','-target','8','-bootclasspath',android,
        '-classpath',sdk/'core-lambda-stubs.jar','-d',classes,*sources,replacement,*sorted((base/'java').glob('*.java')))
    jar=t/'input.jar'
    with zipfile.ZipFile(jar,'w') as z:
        for f in classes.rglob('*.class'):z.write(f,f.relative_to(classes).as_posix())
    java('d8','--min-api','28','--release','--lib',android,'--output',t,jar)
    aapt=sdk/('aapt2'+exe)
    manifest=(base/'AndroidManifest.xml').read_text(encoding='utf8')
    # (the game's version, CMakeLists.txt's TM2PC_VERSION: versionName 1.1.37-android, versionCode 10137, so each
    # release's APK updates the one before it; ReleaseCheck compares the release's tag with the name)
    import re
    game=re.search(r'set\(TM2PC_VERSION "v(\d+)\.(\d+)\.(\d+)"\)',(src/'CMakeLists.txt').read_text(encoding='utf8'))
    x,y,z=map(int,game.groups())
    manifest,n=re.subn(r'android:versionCode="\d+" android:versionName="[^"]*"',
                       'android:versionCode="%d" android:versionName="%d.%d.%d-android"'%(x*10000+y*100+z,x,y,z),manifest)
    assert n==1
    (t/'AndroidManifest.xml').write_text(manifest,encoding='utf-8')
    run(aapt,'compile','--dir','res','-o',t/'res.zip')
    # (OPENTM2_ANDROID_ID: an app of its own beside the released one, for a test build)
    other=os.environ.get('OPENTM2_ANDROID_ID')
    if other:
        text=(t/'AndroidManifest.xml').read_text(encoding='utf-8')
        (t/'AndroidManifest.xml').write_text(text.replace('android:label="OpenTM2"','android:label="OpenTM2 Test"'),encoding='utf-8')
    run(aapt,'link','-o',t/'shell.apk','--manifest',t/'AndroidManifest.xml','-I',android,
        *(['--rename-manifest-package',other] if other else []),t/'res.zip')
    libs={'libSDL3.so':arm/'third_party/psyz/psyz/sdl/libSDL3.so','libmain.so':arm/'libmain.so'}
    defaults=b'[mods]\n'
    hashes={}
    runtime={}
    def asset(z,name,data):
        original=hashlib.sha256(data).hexdigest()
        hashes[name]=hashlib.sha256(data).digest()
        runtime[name.removeprefix('assets/runtime/')]=[hashes[name].hex(),original]
        z.writestr(name,data)
    with zipfile.ZipFile(t/'shell.apk','a',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
        z.write(t/'classes.dex','classes.dex')
        for name,lib in libs.items():
            run(strip,'--strip-unneeded','-o',t/name,lib)
            z.write(t/name,'lib/arm64-v8a/'+name)
        for folder in ('fonts','art','mods'):
            for f in sorted((src/'assets'/folder).rglob('*')):
                if f.is_file():asset(z,'assets/runtime/'+f.relative_to(src/'assets').as_posix(),f.read_bytes())
        z.writestr('assets/mod-defaults.ini',defaults)
        z.writestr('assets/runtime-index.json',json.dumps(runtime,sort_keys=True,separators=(',',':')).encode('utf-8'))
        for k,v in {'OpenTM2':src/'LICENSE','SDL':sdl/'LICENSE.txt','Opus':src/'third_party/opus/COPYING',
                    'PSY-Z':src/'third_party/psyz/LICENSE','miniz':src/'third_party/miniz/LICENSE'}.items():
            if v.is_file():z.write(v,'assets/notices/'+k+'.txt')
    run(sdk/('zipalign'+exe),'-P','16','-f','4',t/'shell.apk',out)
print(out)
