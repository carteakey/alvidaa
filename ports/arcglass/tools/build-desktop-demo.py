#!/usr/bin/env python3
"""Build a fresh local Cocoa window around the existing native C/GLES Home.

No network, TV access, deletion, or modification of existing build artifacts.
The installed host ANGLE libraries are referenced, never redistributed.
"""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
from datetime import datetime, timezone

ROOT = Path(__file__).resolve().parents[1]
ANGLE = Path('/Applications/Visual Studio Code.app/Contents/Frameworks/Electron Framework.framework/Versions/A/Libraries')
SOURCES = [
    'native/home/' + name + '.c' for name in (
        'renderer', 'scene', 'catalog', 'input', 'replay-script', 'preferences',
        'preferences-store', 'load-assets', 'wallpaper-picker', 'preference-jobs',
        'runtime', 'actions')
] + ['native/platform/' + name + '.c' for name in (
    'control-message', 'native-key-symbols', 'csp-key-message')]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    for name in ('libEGL.dylib', 'libGLESv2.dylib'):
        if not (ANGLE / name).is_file():
            raise SystemExit('Installed Visual Studio Code ANGLE libraries are required.')
    assets = ROOT / 'build/native-wallpapers/wall-bg1'
    if not (assets / 'catalog.txt').is_file():
        raise SystemExit('The prepared wallpaper catalog is required.')
    stamp = datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    out = ROOT / 'build/desktop-demo' / stamp
    out.mkdir(parents=True, exist_ok=False)
    bundle = out / 'ArcGlass Demo.app'
    contents = bundle / 'Contents'
    binary_dir = contents / 'MacOS'
    binary_dir.mkdir(parents=True)
    resources = contents / 'Resources'
    resources.mkdir()
    shutil.copytree(assets, resources / 'Home')
    objects = out / 'objects'
    objects.mkdir()
    (out / 'captures').mkdir()
    shaders = '\n'.join(
        'static const char *ag_home_quad_' + label + '_source = ' +
        json.dumps((ROOT / 'native/home' / name).read_text()) + ';'
        for label, name in [('vertex', 'quad.vert'), ('fragment', 'quad.frag')])
    (objects / 'native-home-shaders.h').write_text(shaders + '\n')
    flags = ['-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
             '-I' + str(ROOT / 'build/native-sdk/include'), '-I' + str(objects),
             '-I' + str(ROOT / 'native/home'), '-I' + str(ROOT / 'native/platform')]
    environment = dict(os.environ)
    environment['CLANG_MODULE_CACHE_PATH'] = str(out / 'clang-cache')
    object_paths = []
    with (out / 'build.log').open('x') as log:
        for relative in SOURCES + ['tools/demo-native-home.m']:
            obj = objects / (Path(relative).stem + '.o')
            extra = ['-fobjc-arc'] if relative.endswith('.m') else []
            subprocess.run(['clang', *flags, *extra, '-c', str(ROOT / relative),
                            '-o', str(obj)], check=True, env=environment,
                           cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
            object_paths.append(str(obj))
        binary = binary_dir / 'ArcGlassDemo'
        subprocess.run(['clang', *object_paths, '-framework', 'Cocoa',
                        '-framework', 'AVFoundation', '-framework', 'CoreMedia',
                        '-framework', 'CoreVideo', '-o', str(binary)],
                       check=True, env=environment, cwd=ROOT,
                       stdout=log, stderr=subprocess.STDOUT)
    with (contents / 'Info.plist').open('xb') as stream:
        plistlib.dump({
            'CFBundleName': 'ArcGlass Demo', 'CFBundleDisplayName': 'ArcGlass Demo',
            'CFBundleIdentifier': 'local.arcglass.desktop-demo',
            'CFBundleExecutable': 'ArcGlassDemo', 'CFBundlePackageType': 'APPL',
            'NSHighResolutionCapable': True, 'ArcGlassANGLEDirectory': str(ANGLE),
        }, stream)
    manifest = {
        'schema': 1, 'createdUTC': stamp, 'bundle': str(bundle),
        'renderer': 'existing native C/GLES2 through host ANGLE',
        'wallpaper': 'bg1', 'tvConnected': False,
        'applicationLaunching': False, 'binarySHA256': digest(binary),
        'sourceSHA256': {p: digest(ROOT / p) for p in SOURCES + [
            'tools/demo-native-home.m', 'tools/preview-native-home.c',
            'tools/preview-native-wallpapers.h', 'native/home/quad.vert',
            'native/home/quad.frag']},
        'assetSHA256': {p.name: digest(p) for p in sorted((resources / 'Home').iterdir()) if p.is_file()},
    }
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    (out / 'README.txt').write_text(
        'ArcGlass native desktop demo\n\n'
        'Open ArcGlass Demo.app. Arrow keys navigate, Return selects, Space edits\n'
        'the dock; Left/Right moves a dock item, Return confirms, Escape cancels.\n'
        'Escape from the normal dock or Command-Q closes the desktop window.\n\n'
        'This uses the existing C/GLES Home renderer and the ALVIDAA wallpaper.\n'
        'It does not contact the TV or launch apps. It is desktop interaction\n'
        'evidence; TV display recovery remains a separate unresolved requirement.\n'
        'The Mac wrapper reads rendered pixels into Cocoa; this is not a proposed\n'
        'TV frame transport. Visual Studio Code must remain installed for ANGLE.\n')
    print(json.dumps({'bundle': str(bundle), 'evidence': str(out)}, indent=2))


if __name__ == '__main__':
    main()
