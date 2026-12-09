#!/usr/bin/env python3
"""Build a ROM-free source archive for the macOS beta and its pinned SDKs."""
import argparse
import io
from pathlib import Path
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]

def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args])

def add_archive(out, repo, revision, paths, prefix):
    data = git(repo, 'archive', '--format=zip', revision, '--', *paths)
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        for item in archive.infolist():
            if item.is_dir():
                continue
            if item.external_attr >> 28 == 10:
                raise ValueError(f'Unexpected symlink: {item.filename}')
            content = archive.read(item)
            item.filename = prefix + item.filename
            item.compress_type = zipfile.ZIP_DEFLATED
            out.writestr(item, content)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--sdk', required=True, type=Path)
    parser.add_argument('--au-sdk', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    commit = git(ROOT, 'rev-parse', 'HEAD').decode().strip()
    paths = git(ROOT, 'show', f'{commit}:tools/source-files.txt').decode().splitlines()
    paths += ['installer/macos', 'vst3/macos', 'tools/macos_source_archive.py',
              'tools/source-files.txt', 'tools/macos_presets.py',
              '.github/workflows/stimmverk-macos.yml']
    with zipfile.ZipFile(args.output, 'w') as out:
        add_archive(out, ROOT, commit, paths, 'Stimmverk/')
        add_archive(out, args.sdk, 'HEAD', ['CMakeLists.txt', 'LICENSE.txt'], 'Stimmverk/vst3sdk/')
        for module in ('base', 'cmake', 'pluginterfaces', 'public.sdk', 'vstgui4'):
            add_archive(out, args.sdk / module, 'HEAD', ['.'], f'Stimmverk/vst3sdk/{module}/')
        add_archive(out, args.au_sdk, 'HEAD', ['.'], 'Stimmverk/AudioUnitSDK/')
        out.writestr('Stimmverk/MACOS-SOURCE-INFO.txt', f'STIMMVERK commit {commit}\nVST3 SDK 3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96\nAudioUnit SDK bd98b31feff57a15989fcfab4cd86dc63382b1ac\n')

if __name__ == '__main__':
    main()
