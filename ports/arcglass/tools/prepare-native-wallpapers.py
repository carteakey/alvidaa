#!/usr/bin/env python3
"""Prepare an offline RGB wallpaper pack without changing photos or old builds."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
RGB_PROFILE = 'arcglass-home-rgb8-grid-gutter2-v1'
PAGE_SIZE, MAX_ITEMS, MAX_PAGES = 9, 64, 8
RGB_BYTES, STATIC_BYTES, BUNDLE_BYTES = 9881376, 12297392, 22178768
PAGE_BYTES = 1280 * 720 * 3
LEGACY_TEXTURES = (
    ('wallpaper.rgba', 1920, 1080), ('deck-blur.rgba', 960, 540),
    ('grid-frost.rgba', 320, 180), ('grid-deck-blur.rgba', 960, 540),
    ('shelf-shadow.rgba', 1920, 360), ('glass-tint.rgba', 1824, 191),
    ('focus-shadow.rgba', 512, 384), ('favorites-atlas.rgba', 2048, 256),
    ('apps-atlas.rgba', 2048, 512), ('topbar.rgba', 1920, 105),
    ('top-focus.rgba', 92, 72), ('grid-title.rgba', 450, 54),
    ('clock-atlas.rgba', 512, 64),
)
ROLES = dict(wallpaper=0, deck_blur=1, grid_frost=2, grid_deck_blur=3,
             shelf_shadow=4, glass_tint=5, focus_shadow=6, topbar=9,
             top_focus=10, title=11)
ID_PATTERN = re.compile(r'[a-z0-9][a-z0-9-]{0,62}\Z', re.ASCII)
FILE_PATTERN = re.compile(r'[A-Za-z0-9][A-Za-z0-9_.-]{0,126}\Z', re.ASCII)
NUMBER_PATTERN = re.compile(r'[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?\Z', re.ASCII)


def checked_id(value):
    if not isinstance(value, str) or not ID_PATTERN.fullmatch(value):
        raise ValueError('Wallpaper ID must be a bounded lowercase ASCII ID')
    return value


def checked_basename(value):
    if (not isinstance(value, str) or not FILE_PATTERN.fullmatch(value)
            or '..' in value):
        raise ValueError('Asset filename must be a bounded ASCII basename')
    return value


def parse_wallpaper_manifest(source):
    """Parse only the literal WALLPAPERS array; never evaluate JavaScript."""
    if not isinstance(source, str) or len(source) > 1024 * 1024 or '\0' in source:
        raise ValueError('Invalid wallpaper manifest text')
    matches = list(re.finditer(r'\bvar\s+WALLPAPERS\s*=\s*', source))
    if len(matches) != 1:
        raise ValueError('Expected one literal WALLPAPERS declaration')
    cursor = matches[0].end()
    decoder = json.JSONDecoder()

    def whitespace():
        nonlocal cursor
        while cursor < len(source) and source[cursor] in ' \t\r\n':
            cursor += 1

    def token(value):
        nonlocal cursor
        whitespace()
        if not source.startswith(value, cursor):
            raise ValueError('Wallpaper array contains unsupported JavaScript')
        cursor += len(value)

    token('[')
    entries = []
    while True:
        whitespace()
        if source.startswith(']', cursor):
            token(']')
            break
        token('{')
        entry = {}
        while True:
            whitespace()
            match = re.match(r'[A-Za-z_][A-Za-z_0-9]*', source[cursor:])
            if not match:
                raise ValueError('Expected literal wallpaper field name')
            key = match.group()
            cursor += len(key)
            if key not in ('id', 'name', 'category', 'file') or key in entry:
                raise ValueError('Unknown or duplicate wallpaper field')
            token(':')
            whitespace()
            if not source.startswith('"', cursor):
                raise ValueError('Wallpaper values must be JSON string literals')
            try:
                value, cursor = decoder.raw_decode(source, cursor)
            except json.JSONDecodeError as error:
                raise ValueError('Invalid literal wallpaper string') from error
            if (not isinstance(value, str) or not 1 <= len(value) <= 128
                    or any(ord(c) < 32 or 0xD800 <= ord(c) <= 0xDFFF for c in value)):
                raise ValueError('Invalid wallpaper label')
            entry[key] = value
            whitespace()
            if source.startswith('}', cursor):
                token('}')
                break
            token(',')
        if set(entry) != {'id', 'name', 'category', 'file'}:
            raise ValueError('Incomplete wallpaper entry')
        checked_id(entry['id'])
        checked_basename(entry['file'])
        entries.append(entry)
        if len(entries) > MAX_ITEMS:
            raise ValueError('Wallpaper manifest exceeds 64 items')
        whitespace()
        if source.startswith(']', cursor):
            token(']')
            break
        token(',')
        whitespace()
        if source.startswith(']', cursor):
            raise ValueError('Trailing array commas are not supported')
    token(';')
    if not entries or len({e['id'] for e in entries}) != len(entries):
        raise ValueError('Wallpaper IDs must be present and unique')
    if len({e['file'] for e in entries}) != len(entries):
        raise ValueError('Wallpaper source filenames must be unique')
    return entries


def select_wallpapers(entries, ids=None):
    if ids is None:
        return list(entries)
    selected = [checked_id(value.strip()) for value in ids.split(',')]
    lookup = {entry['id']: entry for entry in entries}
    if len(selected) > MAX_ITEMS or len(set(selected)) != len(selected):
        raise ValueError('Requested wallpaper IDs must be unique and bounded')
    if any(value not in lookup for value in selected):
        raise ValueError('Requested wallpaper ID is absent from the literal manifest')
    return [lookup[value] for value in selected]


def rgba_to_rgb(data, width, height):
    if (type(width) is not int or type(height) is not int or width <= 0 or height <= 0
            or width > 4096 or height > 4096 or len(data) != width * height * 4):
        raise ValueError('Incorrect RGBA dimensions or byte count')
    # Inspect every alpha before stripping any channel. These textures must be
    # opaque; transparent static assets retain their original RGBA bytes.
    if data[3::4] != b'\xff' * (width * height):
        raise ValueError('Cannot convert a nonopaque RGBA texture to RGB8')
    result = bytearray(width * height * 3)
    for channel in range(3):
        result[channel::3] = data[channel::4]
    return bytes(result)


def extrude_rgb(canvas, width, height, pixels, source_width, source_height, x, y, gutter=2):
    values = (width, height, source_width, source_height, x, y, gutter)
    if (any(type(v) is not int for v in values) or min(width, height, source_width,
            source_height) <= 0 or gutter < 1 or x < gutter or y < gutter
            or x + source_width + gutter > width or y + source_height + gutter > height
            or len(canvas) != width * height * 3
            or len(pixels) != source_width * source_height * 3):
        raise ValueError('Invalid RGB extrusion bounds')
    for dy in range(-gutter, source_height + gutter):
        row = min(source_height - 1, max(0, dy))
        start = row * source_width * 3
        strip = pixels[start:start + source_width * 3]
        strip = strip[:3] * gutter + strip + strip[-3:] * gutter
        target = ((y + dy) * width + x - gutter) * 3
        canvas[target:target + len(strip)] = strip


def pack_grid_rgb(deck_rgb, frost_rgb):
    canvas = bytearray(964 * 728 * 3)  # Unused lower-right region remains black.
    extrude_rgb(canvas, 964, 728, deck_rgb, 960, 540, 2, 2)
    extrude_rgb(canvas, 964, 728, frost_rgb, 320, 180, 2, 546)
    return bytes(canvas)


def _uint(value, maximum):
    if not re.fullmatch(r'(0|[1-9][0-9]*)', value) or int(value) > maximum:
        raise ValueError('Invalid catalog unsigned integer')
    return int(value)


def _uv(values):
    if len(values) != 4 or not all(NUMBER_PATTERN.fullmatch(value) for value in values):
        raise ValueError('Expected four catalog UV values')
    numbers = [float(value) for value in values]
    if (not all(math.isfinite(v) for v in numbers) or min(numbers) < 0
            or numbers[2] <= 0 or numbers[3] <= 0
            or numbers[0] + numbers[2] > 1.00000001
            or numbers[1] + numbers[3] > 1.00000001):
        raise ValueError('Invalid catalog UV extent')
    return list(values)  # Preserve all original lexical UV precision.


def _decimal(value):
    return format(value, '.12f').rstrip('0').rstrip('.')


def remap_catalog(text):
    """Validate the 13-texture legacy profile and return remapped owned metadata."""
    if not text or len(text) > 65536 or '\0' in text:
        raise ValueError('Invalid catalog extent')
    textures, bindings, sprites, glyphs = [], {}, [], []
    revision_seen = False
    records_started = False
    for line in text.splitlines():
        if len(line) > 512:
            raise ValueError('Catalog line exceeds limit')
        fields = line.split()
        if not fields or fields[0].startswith('#'):
            continue
        kind = fields[0]
        if kind == 'revision' and len(fields) == 2 and not revision_seen and not textures:
            if _uint(fields[1], 2**64 - 1) == 0:
                raise ValueError('Catalog revision must be nonzero')
            revision_seen = True
        elif kind == 'texture' and len(fields) == 4 and revision_seen and not records_started:
            checked_basename(fields[1])
            textures.append((fields[1], _uint(fields[2], 4096), _uint(fields[3], 4096)))
        elif kind == 'bind' and len(fields) in (3, 7) and textures:
            records_started = True
            role, index = fields[1], _uint(fields[2], 12)
            if role not in ROLES or role in bindings or index != ROLES[role]:
                raise ValueError('Unexpected or duplicate legacy role/index')
            bindings[role] = {'texture': index, 'uv': _uv(fields[3:]) if len(fields) == 7
                              else ['0', '0', '1', '1']}
        elif kind == 'sprite' and len(fields) == 8 and fields[1] in ('favorite', 'app'):
            records_started = True
            index, texture = _uint(fields[2], 10), _uint(fields[3], 12)
            if texture < 4:
                raise ValueError('Legacy sprite must use an unchanged static texture')
            sprites.append({'kind': fields[1], 'index': index, 'texture': texture - 1,
                            'uv': _uv(fields[4:])})
        elif kind == 'glyph' and len(fields) == 10:
            records_started = True
            index, texture = _uint(fields[1], 10), _uint(fields[2], 12)
            if not all(NUMBER_PATTERN.fullmatch(value) for value in fields[7:]):
                raise ValueError('Invalid legacy glyph numeric token')
            metrics = [float(value) for value in fields[7:]]
            if texture < 4 or not all(math.isfinite(v) and 0 < v <= 512 for v in metrics):
                raise ValueError('Invalid legacy glyph texture/metrics')
            glyphs.append({'index': index, 'texture': texture - 1, 'uv': _uv(fields[3:7]),
                           'metrics': fields[7:]})
        else:
            raise ValueError('Unsupported, duplicate or misplaced catalog record')
    if tuple(textures) != LEGACY_TEXTURES or set(bindings) != set(ROLES):
        raise ValueError('Catalog does not match the exact 13-texture legacy profile')
    for kind, count in (('favorite', 6), ('app', 11)):
        if sorted(s['index'] for s in sprites if s['kind'] == kind) != list(range(count)):
            raise ValueError('Incomplete or duplicate legacy sprite records')
    if sorted(g['index'] for g in glyphs) != list(range(11)):
        raise ValueError('Incomplete or duplicate legacy clock glyphs')
    for binding in bindings.values():
        if binding['texture'] >= 4:
            binding['texture'] -= 1
    bindings['grid_deck_blur'] = {'texture': 2, 'uv': [_decimal(v) for v in
                                                   (2/964, 2/728, 960/964, 540/728)]}
    bindings['grid_frost'] = {'texture': 2, 'uv': [_decimal(v) for v in
                                               (2/964, 546/728, 320/964, 180/728)]}
    new_textures = [('wallpaper.rgb', 1920, 1080, 'rgb8'),
                    ('deck-blur.rgb', 960, 540, 'rgb8'),
                    ('grid-combined.rgb', 964, 728, 'rgb8')]
    new_textures += [(name, w, h, 'rgba8') for name, w, h in textures[4:]]
    return {'textures': [{'name': n, 'width': w, 'height': h, 'format': f}
                         for n, w, h, f in new_textures],
            'bindings': bindings, 'sprites': sprites, 'glyphs': glyphs}


def canonical_revision(wallpaper_id, metadata, texture_bytes):
    checked_id(wallpaper_id)
    canonical = json.dumps(metadata, sort_keys=True, ensure_ascii=False,
                           separators=(',', ':'), allow_nan=False).encode('utf-8')
    digest = hashlib.sha256(RGB_PROFILE.encode('ascii') + b'\0' + wallpaper_id.encode('ascii') + b'\0')
    digest.update(len(canonical).to_bytes(8, 'big'))
    digest.update(canonical)
    for pixels in texture_bytes:
        digest.update(len(pixels).to_bytes(8, 'big'))
        digest.update(pixels)
    return str(int.from_bytes(digest.digest()[:8], 'big') or 1)


def catalog_text(metadata, revision):
    if not isinstance(revision, str) or _uint(revision, 2**64 - 1) == 0:
        raise ValueError('Invalid output revision')
    lines = ['# RGB8 wallpaper bundle; static RGBA and source UVs retained.', 'revision ' + revision]
    for texture in metadata['textures']:
        suffix = ' rgb8' if texture['format'] == 'rgb8' else ''
        lines.append(f"texture {texture['name']} {texture['width']} {texture['height']}" + suffix)
    for role, binding in sorted(metadata['bindings'].items()):
        lines.append(f"bind {role} {binding['texture']} " + ' '.join(binding['uv']))
    for sprite in metadata['sprites']:
        lines.append(f"sprite {sprite['kind']} {sprite['index']} {sprite['texture']} " + ' '.join(sprite['uv']))
    for glyph in metadata['glyphs']:
        lines.append(f"glyph {glyph['index']} {glyph['texture']} " + ' '.join(glyph['uv'] + glyph['metrics']))
    return '\n'.join(lines) + '\n'


def fresh_output(path):
    path = Path(path).absolute()
    # mkdir is exclusive, including against an existing empty directory/symlink.
    # Never remove a requested destination, either before work or after failure.
    path.mkdir(mode=0o755, parents=False, exist_ok=False)
    return path


def read_regular(path, maximum, exact=None):
    path = Path(path)
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_size > maximum:
        raise ValueError(f'Expected bounded regular local file: {path.name}')
    data = path.read_bytes()
    if len(data) != info.st_size or (exact is not None and len(data) != exact):
        raise ValueError(f'Incorrect file byte count: {path.name}')
    return data


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def write_json(path, value):
    with Path(path).open('x', encoding='utf-8') as stream:
        json.dump(value, stream, sort_keys=True, ensure_ascii=False, indent=2, allow_nan=False)
        stream.write('\n')


def build_bundle(prepared, destination, item, source_info, static_base=None):
    metadata = remap_catalog(read_regular(prepared / 'catalog.txt', 65536).decode('ascii'))
    old_pixels = [read_regular(prepared / name, w*h*4, w*h*4)
                  for name, w, h in LEGACY_TEXTURES]
    rgb = [rgba_to_rgb(pixels, w, h) for pixels, (_, w, h) in zip(old_pixels[:4], LEGACY_TEXTURES)]
    pixels = [rgb[0], rgb[1], pack_grid_rgb(rgb[3], rgb[2])] + old_pixels[4:]
    if sum(map(len, pixels[:3])) != RGB_BYTES or sum(map(len, pixels[3:])) != STATIC_BYTES:
        raise ValueError('Wallpaper texture byte budget differs from RGB profile')
    if sum(map(len, pixels)) != BUNDLE_BYTES:
        raise ValueError('Incorrect full wallpaper bundle byte budget')
    for texture, data in zip(metadata['textures'], pixels):
        texture.update(bytes=len(data), sha256=sha256(data))
    revision_metadata = {'wallpaper': item, 'sources': source_info, 'catalog': metadata}
    revision = canonical_revision(item['id'], revision_metadata, pixels)
    destination.mkdir()
    for index, (texture, data) in enumerate(zip(metadata['textures'], pixels)):
        path = destination / texture['name']
        if index >= 3 and static_base is not None:
            base = static_base / texture['name']
            if read_regular(base, len(data), len(data)) != data:
                raise ValueError('Static RGBA bytes changed between wallpaper preparations')
            try:
                os.link(base, path)
            except OSError:
                with path.open('xb') as stream:
                    stream.write(data)
        else:
            with path.open('xb') as stream:
                stream.write(data)
    catalog = catalog_text(metadata, revision).encode('ascii')
    (destination / 'catalog.txt').write_bytes(catalog)
    (destination / 'wallpaper.id').write_text(item['id'] + '\n', encoding='ascii')
    manifest = dict(metadata, schema='arcglass-wallpaper-bundle-1', rgbProfile=RGB_PROFILE,
                    id=item['id'], name=item['name'], category=item['category'], revision=revision,
                    sourceFiles=source_info, textureBytes=BUNDLE_BYTES,
                    catalogSha256=sha256(catalog), logicalSize=[1280, 720], outputSize=[1920, 1080])
    write_json(destination / 'assets.json', manifest)
    return manifest


def wallpaper_source(root, filename):
    local = root / 'launcher/wallpapers' / filename
    return local if local.is_file() else root.parents[1] / 'launcher/bg' / filename


def page_metadata(items, root):
    result = []
    for item in items:
        thumbnail = root / 'launcher/wallpapers/thumbs' / (Path(item['file']).stem + '.jpg')
        image = thumbnail if thumbnail.is_file() and not thumbnail.is_symlink() else wallpaper_source(root, item['file'])
        read_regular(image, 32 * 1024 * 1024)
        result.append(dict(id=item['id'], name=item['name'], category=item['category'], image=str(image)))
    return {'schema': 'arcglass-wallpaper-pages-1', 'items': result}


def prepare_pack(output, ids=None, asset_tool=None):
    entries = parse_wallpaper_manifest(read_regular(ROOT / 'launcher/wallpaper-picker.js', 1024*1024).decode('utf-8'))
    items = select_wallpapers(entries, ids)
    tool = Path(asset_tool or ROOT / 'build/native-home/prepare-assets').absolute()
    read_regular(tool, 64 * 1024 * 1024)
    if not os.access(tool, os.X_OK):
        raise ValueError('Asset tool must already be an executable host preparation tool')
    source_info = {}
    pages_metadata = page_metadata(items, ROOT)
    for item, page in zip(items, pages_metadata['items']):
        paths = {wallpaper_source(ROOT, item['file']), Path(page['image'])}
        source_info[item['id']] = [{'path': os.path.relpath(p,ROOT),
                                   'sha256': sha256(read_regular(p, 32*1024*1024)),
                                   'bytes': p.stat().st_size} for p in sorted(paths)]
    output = fresh_output(output)
    # Only this private, uniquely owned temporary directory is ever cleaned up.
    with tempfile.TemporaryDirectory(prefix='arcglass-wallpaper-pack-') as scratch:
        temporary = Path(scratch)
        helper = temporary / 'prepare-wallpaper-pages'
        environment = dict(os.environ, CLANG_MODULE_CACHE_PATH=str(temporary / 'clang-cache'))
        subprocess.run(['clang', '-O2', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                        '-framework', 'AppKit', str(ROOT / 'tools/prepare-native-wallpaper-pages.m'),
                        '-o', str(helper)], check=True, env=environment)
        write_json(temporary / 'pages.json', pages_metadata)
        manifests = []
        base = None
        for item in items:
            generated = temporary / ('generated-' + item['id'])
            subprocess.run([str(tool), str(ROOT), str(generated), '--wallpaper', item['file']], check=True)
            bundle = output / ('wall-' + item['id'])
            manifest = build_bundle(generated, bundle, item, source_info[item['id']], base)
            if base is None:
                base = bundle
            manifests.append(dict(id=item['id'], name=item['name'], category=item['category'],
                                  bundle=bundle.name, revision=manifest['revision'],
                                  textureBytes=manifest['textureBytes'], textures=manifest['textures'],
                                  catalogSha256=manifest['catalogSha256'],
                                  assetsSha256=sha256((bundle / 'assets.json').read_bytes()),
                                  sourceFiles=manifest['sourceFiles']))
        subprocess.run([str(helper), str(temporary / 'pages.json'), str(output)], check=True)
        pages = []
        for index in range(math.ceil(len(items) / PAGE_SIZE)):
            name = f'page-{index}.rgb'
            data = read_regular(output / name, PAGE_BYTES, PAGE_BYTES)
            pages.append(dict(file=name, width=1280, height=720, format='rgb8',
                              bytes=PAGE_BYTES, sha256=sha256(data)))
        records = ['arcglass-wallpapers 1']
        records += ['page ' + page['file'] for page in pages]
        records += [f"item {item['id']} wall-{item['id']}" for item in items]
        index_bytes = ('\n'.join(records) + '\n').encode('ascii')
        (output / 'wallpapers.txt').write_bytes(index_bytes)
        write_json(output / 'wallpapers.json', dict(schema='arcglass-wallpapers-1',
                   rgbProfile=RGB_PROFILE, pageSize=PAGE_SIZE, maxItems=MAX_ITEMS,
                   pages=pages, items=manifests, wallpaperIndexSha256=sha256(index_bytes),
                   sourceManifest='launcher/wallpaper-picker.js',
                   sourceManifestSha256=sha256((ROOT / 'launcher/wallpaper-picker.js').read_bytes()),
                   scope='offline host-prepared local assets; no TV, network or vendor execution'))
    print(f'Prepared {len(items)} wallpapers / {len(pages)} pages in {output}')
    return output


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path, help='Fresh output directory; never overwritten or removed')
    parser.add_argument('--ids', help='Comma-separated IDs in pack order; default: all literal WALLPAPERS entries')
    parser.add_argument('--asset-tool', type=Path, default=ROOT / 'build/native-home/prepare-assets',
                        help='Existing host prepare-assets executable (never rebuilt or overwritten)')
    args = parser.parse_args(argv)
    try:
        prepare_pack(args.output, args.ids, args.asset_tool)
    except (ValueError, OSError, UnicodeError, subprocess.CalledProcessError) as error:
        print(f'native wallpaper pack: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
