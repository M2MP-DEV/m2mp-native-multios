#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compiles the fixed-function uber-shader variants for the SDL3 GPU backend
into one shader pack per format.

  python3 build_shaders.py --out <folder> [--formats dxil,spirv,msl,glsl]

Formats and tools:
  dxil   dxc (Windows SDK or DXC release), shader model 6.0 -> D3D12
  spirv  glslang (HLSL front end, combined samplers via FF_SPIRV) -> Vulkan
  msl    SPIRV-Cross from the SPIR-V above (--msl-decoration-binding) -> Metal
  glsl   SPIRV-Cross from the SPIR-V above, GLSL ES 3.00 -> GLES3 backend (WebGL2).
         Vertex shaders negate y and map depth to -1..1 (GLES3Device.h, "orientation");
         varyings are renamed v<location> so both stages match by name.
Tools are looked up in PATH, then --dxc/--glslang/--spirv-cross. A format whose
tool is missing is skipped with a message; dxil is enough for D3D12 on Windows.

Variants (shaders/README.md, "Variants"): vertex shader per layout id
of ff/FFTranslator.h (bit0 RHW, bit1 NORMAL, bit2 DIFFUSE, bit3 SPECULAR,
bits4-5 texture sets 0..2) = 48 variants; pixel shader per stage count 1..3,
plus post-processing pixel shaders from key 16 on (16 = CAS sharpening, 17 = EASU
upscaling).
Sun shadows (m2mp): receivers FF_SHADOW = vertex key 0x100 | layout id (no RHW),
pixel key 32 + stage count (4 samplers, slot 3 the shadow atlas, 3 uniform
buffers); the caster's pixel shader is key 48.

Pack layout (little endian), read by SDL3GPU/SDLGPUDevice.cpp and GLES3/GLES3Device.cpp:
  "M2SH" u32 version=1 u32 count
  count x { u32 key, u8 stage (0 vertex, 1 pixel), u8 format (rhi::ShaderFormat),
            u8 samplers, u8 uniformBuffers, char entry[16], u32 offset, u32 size }
  blobs
"""
import argparse, concurrent.futures, os, shutil, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'ff_uber.hlsl')
FORMAT_ID = {'dxbc': 0, 'dxil': 1, 'spirv': 2, 'msl': 3, 'metallib': 4, 'glsl': 5}
VERSION = 1

def vs_variants():
    for lid in range(64):
        tex = (lid >> 4) & 3
        if tex > 2:
            continue
        d = ['FF_STAGE_VS']
        if lid & 1: d.append('FF_VTX_RHW')
        if lid & 2: d.append('FF_VTX_NORMAL')
        if lid & 4: d.append('FF_VTX_DIFFUSE')
        if lid & 8: d.append('FF_VTX_SPECULAR')
        if tex >= 1: d.append('FF_VTX_TEX0')
        if tex >= 2: d.append('FF_VTX_TEX1')
        yield lid, 0, d, 'VSMain', 0, 2
        # sun shadow receivers (rhi::PipelineDesc::ffShadowReceiver)
        if not lid & 1:
            yield 0x100 | lid, 0, d + ['FF_SHADOW'], 'VSMain', 0, 3

def ps_variants():
    for n in (1, 2, 3):
        yield n, 1, ['FF_STAGE_PS', 'FF_NUM_STAGES=%d' % n], 'PSMain', n, 2
    # post-processing pixel shaders (key >= 16, rhi::PipelineDesc::ffPixelKey):
    # 16 = CAS-like sharpening with bilinear upscaling (resolution scaling)
    yield 16, 1, ['FF_STAGE_PS', 'FF_NUM_STAGES=1', 'FF_POST_CAS'], 'PSCas', 1, 2
    # 17 = FSR-1-like upscaling (EASU), followed by 16 at full resolution
    yield 17, 1, ['FF_STAGE_PS', 'FF_NUM_STAGES=1', 'FF_POST_EASU'], 'PSEasu', 1, 2
    # sun shadows: receivers 32 + stages, caster 48
    for n in (1, 2, 3):
        yield 32 + n, 1, ['FF_STAGE_PS', 'FF_NUM_STAGES=%d' % n, 'FF_SHADOW'], 'PSMain', 4, 3
    yield 48, 1, ['FF_STAGE_PS', 'FF_NUM_STAGES=1', 'FF_SHADOW_CASTER'], 'PSShadowCaster', 1, 2

def find_tool(name, given, extra=()):
    for c in ([given] if given else []) + [shutil.which(name)] + list(extra):
        if c and os.path.isfile(c):
            return c
    return None

def sdk_dxc():
    base = os.path.join(os.environ.get('ProgramFiles(x86)', ''), 'Windows Kits', '10', 'bin')
    if not os.path.isdir(base):
        return []
    vers = sorted((v for v in os.listdir(base) if v.startswith('10.')), reverse=True)
    return [os.path.join(base, v, 'x64', 'dxc.exe') for v in vers]

def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(' '.join(cmd) + '\n' + r.stdout + r.stderr)

def compile_dxil(dxc, var, tmp):
    key, stage, defs, entry = var[:4]
    out = os.path.join(tmp, 'dxil_%d_%d.bin' % (stage, key))
    cmd = [dxc, '-nologo', '-T', ('vs_6_0' if stage == 0 else 'ps_6_0'), '-E', entry, '-O3', '-DFF_SDL']
    cmd += ['-D' + d for d in defs] + ['-Fo', out, SRC]
    run(cmd)
    return open(out, 'rb').read(), entry

def compile_spirv(glslang, var, tmp):
    key, stage, defs, entry = var[:4]
    out = os.path.join(tmp, 'spv_%d_%d.spv' % (stage, key))
    cmd = [glslang, '-D', '-V', '-S', ('vert' if stage == 0 else 'frag'), '-e', entry, '--source-entrypoint', entry,
           '--hlsl-dx9-compatible', '-DFF_SDL', '-DFF_SPIRV'] + ['-D' + d for d in defs] + ['-o', out, SRC]
    run(cmd)
    return open(out, 'rb').read(), entry

def compile_msl(spvc, spv_path, var, tmp):
    key, stage, defs, entry = var[:4]
    out = os.path.join(tmp, 'msl_%d_%d.metal' % (stage, key))
    run([spvc, spv_path, '--msl', '--msl-version', '20100', '--msl-decoration-binding', '--output', out])
    return open(out, 'rb').read(), entry

def compile_glsl(spvc, spv_path, var, tmp):
    key, stage, defs, entry = var[:4]
    out = os.path.join(tmp, 'glsl_%d_%d.glsl' % (stage, key))
    cmd = [spvc, spv_path, '--es', '--version', '300', '--output', out]
    io = 'out' if stage == 0 else 'in'
    for loc in range(16):
        cmd += ['--rename-interface-variable', io, str(loc), 'v%d' % loc]
    if stage == 0:
        cmd += ['--flip-vert-y', '--fixup-clipspace']
    run(cmd)
    src = open(out, 'rb').read()
    # full precision as on the other backends (WebGL2 always has highp in pixel shaders)
    src = src.replace(b'precision mediump float;', b'precision highp float;')
    return src, 'main'

def write_pack(path, items, fmt):
    header = struct.pack('<4sII', b'M2SH', VERSION, len(items))
    entry_size = 4 + 4 + 16 + 8
    offset = len(header) + entry_size * len(items)
    table, blobs = b'', b''
    for (key, stage, samplers, ubos, entry, blob) in items:
        table += struct.pack('<IBBBB16sII', key, stage, FORMAT_ID[fmt], samplers, ubos, entry.encode()[:15], offset + len(blobs), len(blob))
        blobs += blob
    with open(path, 'wb') as f:
        f.write(header + table + blobs)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--formats', default='dxil,spirv,msl,glsl')
    ap.add_argument('--dxc'); ap.add_argument('--glslang'); ap.add_argument('--spirv-cross')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    variants = list(vs_variants()) + list(ps_variants())
    fmts = a.formats.split(',')
    tools = {
        'dxil': find_tool('dxc', a.dxc, sdk_dxc()),
        'spirv': find_tool('glslangValidator', a.glslang) or find_tool('glslang', a.glslang),
        'msl': find_tool('spirv-cross', a.spirv_cross),
        'glsl': find_tool('spirv-cross', a.spirv_cross),
    }
    tmp = tempfile.mkdtemp(prefix='m2sh_')
    ok = True
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        for fmt in fmts:
            if not tools.get(fmt) or (fmt in ('msl', 'glsl') and not tools.get('spirv')):
                print('skip %s: tool not found' % fmt)
                continue
            def one(v, fmt=fmt):
                if fmt == 'dxil':
                    return compile_dxil(tools['dxil'], v, tmp)
                if fmt == 'spirv':
                    return compile_spirv(tools['spirv'], v, tmp)
                spv = os.path.join(tmp, 'spv_%d_%d.spv' % (v[1], v[0]))
                if not os.path.isfile(spv):
                    compile_spirv(tools['spirv'], v, tmp)
                if fmt == 'glsl':
                    return compile_glsl(tools['glsl'], spv, v, tmp)
                return compile_msl(tools['msl'], spv, v, tmp)
            try:
                res = list(pool.map(one, variants))
            except RuntimeError as e:
                print('FAIL %s:' % fmt); print(e); ok = False
                continue
            items = []
            for v, (blob, entry) in zip(variants, res):
                key, stage, _, _, samplers, ubos = v
                if fmt == 'msl':
                    entry = 'main0' if entry == 'main' else entry
                items.append((key, stage, samplers, ubos, entry, blob))
            path = os.path.join(a.out, 'ff_uber.%s.pack' % fmt)
            write_pack(path, items, fmt)
            print('%s: %d shaders, %d bytes -> %s' % (fmt, len(items), os.path.getsize(path), path))
    shutil.rmtree(tmp, ignore_errors=True)
    return 0 if ok else 1

if __name__ == '__main__':
    sys.exit(main())
