"""Exact renderer identities shared with the local control host."""
from pathlib import Path

REVIEWED = (Path(__file__).resolve().parents[1] / 'control/renderer-sha256.txt').read_text().splitlines()
LEGACY_WASM = '5c994fde696fb26560d55bc36abd713a4131f9d75e92828968478dd5937a2cf5'
TEXTURE_STREAM = '40de4134012324cc8ae9b89466a717b271bc600000fa021b78f12a1ec4ff8957'


def check_renderer(manifest):
    module = manifest.get('wasmSHA256')
    if (module not in REVIEWED or manifest.get('filesSHA256', {}).get('arcglass.wasm') != module
            or manifest.get('textureStream', {}).get('rawSHA256') != TEXTURE_STREAM):
        raise ValueError('Exact reviewed renderer and pixels required')
    return module


def check_admitted_renderer(policy, manifest):
    module = check_renderer(manifest)
    if policy.get('wasmSHA256', LEGACY_WASM) != module:
        raise ValueError('The exact renderer module must also be admitted')
