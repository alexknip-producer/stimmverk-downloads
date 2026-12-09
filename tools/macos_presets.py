#!/usr/bin/env python3
"""Convert the released VST3 factory state chunks to Steinberg AU Wrapper presets."""
import argparse
import plistlib
import struct
from pathlib import Path

CLASS_ID = b'DE65771BCC4146B0AEF5B79D83C3AE45'

def convert(source, dest):
    blob = source.read_bytes()
    if len(blob) < 48:
        raise ValueError(f'Truncated preset: {source}')
    magic, version, class_id, offset = struct.unpack_from('<4sI32sQ', blob)
    if magic != b'VST3' or version != 1 or class_id != CLASS_ID or offset + 8 > len(blob):
        raise ValueError(f'Unsupported preset header: {source}')
    marker, count = struct.unpack_from('<4sI', blob, offset)
    if marker != b'List' or count > 128 or offset + 8 + 20 * count > len(blob):
        raise ValueError(f'Invalid chunk list: {source}')
    chunks = {}
    for i in range(count):
        kind, start, size = struct.unpack_from('<4sQQ', blob, offset + 8 + 20 * i)
        if start > offset or size > offset - start or kind in chunks:
            raise ValueError(f'Invalid chunk: {source}')
        chunks[kind] = blob[start:start + size]
    if not chunks.get(b'Comp') or not chunks.get(b'Cont'):
        raise ValueError(f'Missing state: {source}')
    state = {'version': 0, 'type': int.from_bytes(b'aumu', 'big'),
             'subtype': int.from_bytes(b'Stvk', 'big'),
             'manufacturer': int.from_bytes(b'Vlgs', 'big'), 'name': source.stem,
             'Processor State': chunks[b'Comp'], 'Controller State': chunks[b'Cont']}
    with dest.open('wb') as out:
        plistlib.dump(state, out)

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('source', type=Path)
    p.add_argument('dest', type=Path)
    args = p.parse_args()
    args.dest.mkdir(parents=True, exist_ok=True)
    for src in sorted(args.source.glob('*.vstpreset')):
        convert(src, args.dest / (src.stem + '.aupreset'))
